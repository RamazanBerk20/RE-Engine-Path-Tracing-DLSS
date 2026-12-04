#include <windows.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string_view>
#include <unordered_map>

#include <dxcapi.h>
#include <spdlog/spdlog.h>
#include <wrl/client.h>

#include "REFramework.hpp"
#include "ShaderPatch.hpp"

namespace ptdlss::shader_patch {
namespace {
using Microsoft::WRL::ComPtr;

constexpr uint64_t REQUIRES_RAYTRACING_TIER_1_1 = 0x100000; // D3D_SHADER_REQUIRES_RAYTRACING_TIER_1_1
constexpr std::string_view ZERO = "0.000000e+00";
constexpr std::string_view TWO = "2.000000e+00";

constexpr int RULE_VERSION = 3; // bump when drop_bounce_emission changes: cached results are per rule

std::filesystem::path cache_dir() {
    return REFramework::get_persistent_dir("reframework") / "ptdlss" / std::format("shaders{}", RULE_VERSION);
}

// "  %a = <op> fast float %b, c": the result name and both operands (c may be a constant), or false.
bool parse_binary(std::string_view line, std::string_view op, std::string_view& result, std::string_view& lhs, std::string_view& rhs) {
    if (!line.starts_with("  %")) {
        return false;
    }

    const auto eq = line.find(" = ");

    if (eq == std::string_view::npos) {
        return false;
    }

    result = line.substr(2, eq - 2);
    auto rest = line.substr(eq + 3);
    const auto head = std::string{op} + " fast float ";

    if (!rest.starts_with(head)) {
        return false;
    }

    rest.remove_prefix(head.size());
    const auto comma = rest.find(", ");

    if (comma == std::string_view::npos) {
        return false;
    }

    lhs = rest.substr(0, comma);
    rhs = rest.substr(comma + 2);
    return lhs.starts_with('%') && rhs.find(' ') == std::string_view::npos;
}

// "  %x = phi float [ A, %l1 ], [ B, %l2 ]" with exactly two edges: A and B, or false.
bool parse_phi(std::string_view line, std::string_view& result, std::string_view& a, std::string_view& b) {
    if (!line.starts_with("  %")) {
        return false;
    }

    const auto eq = line.find(" = phi float [ ");

    if (eq == std::string_view::npos) {
        return false;
    }

    result = line.substr(2, eq - 2);
    auto rest = line.substr(eq + std::string_view{" = phi float [ "}.size());
    const auto c1 = rest.find(", ");
    const auto e1 = rest.find(" ], [ ");

    if (c1 == std::string_view::npos || e1 == std::string_view::npos || c1 > e1) {
        return false;
    }

    a = rest.substr(0, c1);
    rest = rest.substr(e1 + std::string_view{" ], [ "}.size());
    const auto c2 = rest.find(", ");

    if (c2 == std::string_view::npos || !rest.ends_with(" ]") || rest.find(" ], [ ") != std::string_view::npos) {
        return false;
    }

    b = rest.substr(0, c2);
    return true;
}

// How often `name` appears as an operand (a whole token) in the text.
size_t count_uses(std::string_view text, std::string_view name) {
    size_t count{};

    for (auto at = text.find(name); at != std::string_view::npos; at = text.find(name, at + name.size())) {
        const auto end = at + name.size();
        const auto next = end < text.size() ? text[end] : '\n';

        if (next == ',' || next == ' ' || next == ')' || next == '\n' || next == ']') {
            ++count;
        }
    }

    return count - 1; // its definition
}

struct Dxc {
    ComPtr<IDxcLibrary> library{};
    ComPtr<IDxcCompiler> compiler{};
    ComPtr<IDxcAssembler> assembler{};
    ComPtr<IDxcValidator> validator{};
};

// The DirectX Shader Compiler next to the mod, loaded once; null without it.
Dxc* dxc() {
    static std::once_flag once{};
    static std::optional<Dxc> instance{};

    std::call_once(once, [] {
        const auto dir = REFramework::get_persistent_dir("reframework") / "dxc";
        const auto compiler_dll = LoadLibraryExW((dir / "dxcompiler.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto validator_dll = LoadLibraryExW((dir / "dxil.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        const auto create_compiler = compiler_dll != nullptr ? (DxcCreateInstanceProc)GetProcAddress(compiler_dll, "DxcCreateInstance") : nullptr;
        const auto create_validator = validator_dll != nullptr ? (DxcCreateInstanceProc)GetProcAddress(validator_dll, "DxcCreateInstance") : nullptr;
        Dxc loaded{};

        if (create_compiler == nullptr || create_validator == nullptr || FAILED(create_compiler(CLSID_DxcLibrary, IID_PPV_ARGS(&loaded.library))) ||
            FAILED(create_compiler(CLSID_DxcCompiler, IID_PPV_ARGS(&loaded.compiler))) ||
            FAILED(create_compiler(CLSID_DxcAssembler, IID_PPV_ARGS(&loaded.assembler))) ||
            FAILED(create_validator(CLSID_DxcValidator, IID_PPV_ARGS(&loaded.validator)))) {
            spdlog::error("[ShaderPatch] The DirectX Shader Compiler is missing from {}: path tracing keeps its white dots", dir.string());
            return;
        }

        instance = std::move(loaded);
    });

    return instance ? &*instance : nullptr;
}

std::string errors_of(IDxcOperationResult* result) {
    ComPtr<IDxcBlobEncoding> errors{};

    if (FAILED(result->GetErrorBuffer(&errors)) || errors == nullptr || errors->GetBufferSize() == 0) {
        return {};
    }

    return std::string{(const char*)errors->GetBufferPointer(), errors->GetBufferSize()};
}
} // namespace

bool uses_ray_queries(const void* bytecode, size_t size) {
    const auto data = (const uint8_t*)bytecode;

    if (size < 32 || memcmp(data, "DXBC", 4) != 0) {
        return false;
    }

    uint32_t count{};
    memcpy(&count, data + 28, 4);

    for (uint32_t i = 0; i < count && 32 + 4 * (i + 1) <= size; ++i) {
        uint32_t offset{};
        memcpy(&offset, data + 32 + 4 * i, 4);

        if (offset + 16 <= size && memcmp(data + offset, "SFI0", 4) == 0) {
            uint64_t flags{};
            memcpy(&flags, data + offset + 8, 8);
            return (flags & REQUIRES_RAYTRACING_TIER_1_1) != 0;
        }
    }

    return false;
}

bool drop_bounce_emission(std::string& text) {
    std::vector<std::string_view> lines{};

    for (size_t start = 0; start < text.size();) {
        const auto end = text.find('\n', start);
        lines.emplace_back(std::string_view{text}.substr(start, (end == std::string::npos ? text.size() : end) - start));
        start = end == std::string::npos ? text.size() : end + 1;
    }

    // Emission at a bounce hit: a phi that is 0 on its first edge (the ray hit nothing that glows).
    std::unordered_map<std::string_view, bool> zero_phis{}; // value: 0 on the first edge

    for (const auto line : lines) {
        std::string_view result{}, a{}, b{};

        if (parse_phi(line, result, a, b) && (a == ZERO || b == ZERO)) {
            zero_phis[result] = a == ZERO;
        }
    }

    // The engine adds the emission x throughput product to the path twice. Two shapes of that in the compiled code:
    // A (RE7, RE2, RE3): three products in a row, each used at least twice (with one bounce there is no loop and
    //   the second use is a phi). Zeroed by replacing the emission with 0.
    // B (RE4): the compiler folded the two adds into "emission * 2.0", then "* throughput", once per colour channel.
    //   Zeroed by replacing the 2.0 with 0.
    // A path tracing shader has exactly one site of A or exactly three of B; anything else is left alone.
    std::vector<size_t> sites_a{};
    std::vector<size_t> sites_b{};

    for (size_t i = 0; i + 3 <= lines.size(); ++i) {
        bool match = true;

        for (size_t k = 0; k < 3 && match; ++k) {
            std::string_view product{}, emission{}, throughput{};
            match = parse_binary(lines[i + k], "fmul", product, emission, throughput) && zero_phis.contains(emission) && zero_phis[emission] &&
                    count_uses(text, product) >= 2;
        }

        if (match) {
            sites_a.push_back(i);
        }
    }

    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        std::string_view doubled{}, emission{}, two{}, product{}, operand{}, throughput{};

        if (parse_binary(lines[i], "fmul", doubled, emission, two) && two == TWO && zero_phis.contains(emission) && zero_phis[emission] &&
            parse_binary(lines[i + 1], "fmul", product, operand, throughput) && operand == doubled) {
            sites_b.push_back(i);
        }
    }

    std::vector<size_t> edits{}; // lines to rewrite

    if (sites_a.size() == 1 && sites_b.empty()) {
        edits = {sites_a[0], sites_a[0] + 1, sites_a[0] + 2};
    } else if (sites_a.empty() && sites_b.size() == 3) {
        edits = sites_b;
    } else {
        return false;
    }

    std::string patched{};
    patched.reserve(text.size());

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string_view result{}, lhs{}, rhs{};

        if (std::find(edits.begin(), edits.end(), i) != edits.end() && parse_binary(lines[i], "fmul", result, lhs, rhs)) {
            patched += rhs == TWO ? std::format("  {} = fmul fast float {}, {}", result, lhs, ZERO) : std::format("  {} = fmul fast float {}, {}", result, ZERO, rhs);
        } else {
            patched += lines[i];
        }

        if (i + 1 < lines.size()) {
            patched += '\n';
        }
    }

    text = std::move(patched);
    return true;
}

std::optional<std::vector<uint8_t>> patch(const void* bytecode, size_t size, uint64_t id) {
    std::error_code ec{};
    const auto patched_file = cache_dir() / std::format("{:016x}.dxil", id);
    const auto none_file = cache_dir() / std::format("{:016x}.none", id);

    if (std::filesystem::exists(none_file, ec)) {
        return std::nullopt;
    }

    if (std::ifstream cached{patched_file, std::ios::binary}; cached) {
        return std::vector<uint8_t>{std::istreambuf_iterator<char>{cached}, std::istreambuf_iterator<char>{}};
    }

    const auto tools = dxc();

    if (tools == nullptr) {
        return std::nullopt;
    }

    // DXC objects are not thread safe; patching is rare (once per shader and game build).
    static std::mutex mutex{};
    std::scoped_lock _{mutex};

    ComPtr<IDxcBlobEncoding> source{};
    ComPtr<IDxcBlobEncoding> disassembly{};

    if (FAILED(tools->library->CreateBlobWithEncodingFromPinned(bytecode, (UINT32)size, 0, &source)) || FAILED(tools->compiler->Disassemble(source.Get(), &disassembly))) {
        spdlog::error("[ShaderPatch] {:016x}: could not disassemble", id);
        return std::nullopt;
    }

    std::string text{(const char*)disassembly->GetBufferPointer(), disassembly->GetBufferSize()};

    while (!text.empty() && text.back() == '\0') {
        text.pop_back();
    }

    std::filesystem::create_directories(cache_dir(), ec);

    if (!drop_bounce_emission(text)) {
        std::ofstream{none_file}; // not the tracer: never looked at again
        return std::nullopt;
    }

    ComPtr<IDxcBlobEncoding> edited{};
    ComPtr<IDxcOperationResult> assembled{};
    ComPtr<IDxcBlob> container{};
    ComPtr<IDxcOperationResult> validated{};
    HRESULT status{};

    if (FAILED(tools->library->CreateBlobWithEncodingFromPinned(text.data(), (UINT32)text.size(), CP_UTF8, &edited)) ||
        FAILED(tools->assembler->AssembleToContainer(edited.Get(), &assembled)) || FAILED(assembled->GetStatus(&status)) || FAILED(status) ||
        FAILED(assembled->GetResult(&container)) || container == nullptr) {
        spdlog::error("[ShaderPatch] {:016x}: could not assemble the patched shader: {}", id, assembled != nullptr ? errors_of(assembled.Get()) : "");
        return std::nullopt;
    }

    if (FAILED(tools->validator->Validate(container.Get(), DxcValidatorFlags_InPlaceEdit, &validated)) || FAILED(validated->GetStatus(&status)) || FAILED(status)) {
        spdlog::error("[ShaderPatch] {:016x}: the patched shader did not validate: {}", id, validated != nullptr ? errors_of(validated.Get()) : "");
        return std::nullopt;
    }

    std::vector<uint8_t> result((const uint8_t*)container->GetBufferPointer(), (const uint8_t*)container->GetBufferPointer() + container->GetBufferSize());
    std::ofstream{patched_file, std::ios::binary}.write((const char*)result.data(), (std::streamsize)result.size());
    spdlog::info("[ShaderPatch] {:016x}: path tracer patched ({} -> {} bytes)", id, size, result.size());
    return result;
}
} // namespace ptdlss::shader_patch
