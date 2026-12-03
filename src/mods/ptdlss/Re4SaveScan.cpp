#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <vector>

#include <windows.h>

#include <utility/FunctionHook.hpp>
#include <utility/Module.hpp>
#include <utility/Scan.hpp>

#include <sdk/GameIdentity.hpp>

#include "Re4SaveScan.hpp"

namespace ptdlss {
namespace {
// The game's big numbers: 34 qwords.
constexpr size_t NUMBER = 0x110;
using Number = std::array<uint8_t, NUMBER>;

// result = base ^ exponent mod modulus. The function also uses base and exponent as its scratch space, so
// what it leaves in them is part of what a caller could see and is remembered too.
struct Entry {
    Number base{};
    Number exponent{};
    Number modulus{};
    Number result{};
    Number base_after{};
    Number exponent_after{};
    uint64_t last_used{};
};

std::unique_ptr<FunctionHook> g_hook{};
std::mutex g_mutex{};
std::vector<Entry> g_entries{};
uint64_t g_clock{};
bool g_verify{};

std::atomic<uint64_t> g_calls{};
std::atomic<uint64_t> g_hits{};
std::atomic<uint64_t> g_mismatches{};
std::atomic<uint64_t> g_computing_microseconds{};
uint64_t g_reported_calls{};

// Dev: how long the game spends decrypting save files in total (dst, src, size, key).
std::unique_ptr<FunctionHook> g_decrypt_hook{};
std::atomic<uint64_t> g_decrypt_microseconds{};
std::atomic<uint64_t> g_decrypt_bytes{};
std::atomic<uint64_t> g_decrypt_calls{};

void* decrypt_hook(void* dst, void* src, size_t size, void* key) {
    const auto start = std::chrono::steady_clock::now();
    const auto returned = g_decrypt_hook->get_original<decltype(decrypt_hook)>()(dst, src, size, key);
    g_decrypt_microseconds += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    g_decrypt_bytes += size;
    ++g_decrypt_calls;
    return returned;
}

void* modular_exponentiation_hook(uint8_t* result, uint8_t* base, uint8_t* exponent, uint8_t* modulus) {
    const auto original = g_hook->get_original<decltype(modular_exponentiation_hook)>();
    ++g_calls;

    Entry entry{};
    memcpy(entry.base.data(), base, NUMBER);
    memcpy(entry.exponent.data(), exponent, NUMBER);
    memcpy(entry.modulus.data(), modulus, NUMBER);

    const auto same = [&](const Entry& other) { return other.base == entry.base && other.exponent == entry.exponent && other.modulus == entry.modulus; };

    {
        std::scoped_lock _{g_mutex};

        if (const auto found = std::find_if(g_entries.begin(), g_entries.end(), same); found != g_entries.end()) {
            found->last_used = ++g_clock;
            ++g_hits;

            if (!g_verify) {
                memcpy(result, found->result.data(), NUMBER);
                memcpy(base, found->base_after.data(), NUMBER);
                memcpy(exponent, found->exponent_after.data(), NUMBER);
                return result; // the function returns its first argument
            }

            entry = *found;
        } else {
            entry.last_used = 0; // marks "not found" for the code below
        }
    }

    const auto remembered = entry.last_used != 0;
    const auto start = std::chrono::steady_clock::now();
    const auto returned = original(result, base, exponent, modulus);
    g_computing_microseconds += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();

    if (remembered) {
        // Verify mode: the game computed it anyway, so the remembered answer can be checked against it.
        if (memcmp(result, entry.result.data(), NUMBER) != 0 || memcmp(base, entry.base_after.data(), NUMBER) != 0 ||
            memcmp(exponent, entry.exponent_after.data(), NUMBER) != 0) {
            ++g_mismatches;
        }

        return returned;
    }

    memcpy(entry.result.data(), result, NUMBER);
    memcpy(entry.base_after.data(), base, NUMBER);
    memcpy(entry.exponent_after.data(), exponent, NUMBER);

    std::scoped_lock _{g_mutex};
    entry.last_used = ++g_clock;

    // A file needs three or four different results; 64 is room for many files' worth.
    if (g_entries.size() < 64) {
        g_entries.push_back(entry);
    } else {
        *std::min_element(g_entries.begin(), g_entries.end(), [](const Entry& a, const Entry& b) { return a.last_used < b.last_used; }) = entry;
    }

    return returned;
}
} // namespace

void install_re4_save_scan_cache() {
    if (!sdk::GameIdentity::get().is_re4() || GetFileAttributesW(L"reframework\\ptdlss_disable.txt") != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    // Dev: with this file present every remembered result is still computed and compared.
    g_verify = GetFileAttributesW(L"reframework\\ptdlss_verify_save_cache.txt") != INVALID_FILE_ATTRIBUTES;

    // push rbp/rbx/rsi/rdi/r14/r15 ; lea rbp, [rsp-0BF8h]: the start of the function.
    const auto function = utility::scan(utility::get_executable(), "40 55 53 56 57 41 56 41 57 48 8D AC 24 08 F4 FF");

    if (!function) {
        return;
    }

    g_hook = std::make_unique<FunctionHook>(*function, &modular_exponentiation_hook);
    g_hook->create();

#ifdef DEVELOPER
    if (const auto decrypt = utility::scan(utility::get_executable(), "40 55 53 57 41 54 41 55 41 56 41 57 48 8D AC 24 50 DE FF FF"); decrypt) {
        g_decrypt_hook = std::make_unique<FunctionHook>(*decrypt, &decrypt_hook);
        g_decrypt_hook->create();
    }
#endif
}

std::string take_re4_save_scan_report() {
    const auto calls = g_calls.load();

    if (calls == g_reported_calls) {
        return {};
    }

    g_reported_calls = calls;
    return std::format("{} modular exponentiations, {} answered from memory, {} ms spent computing; decryption: {} calls, {} MB, {} ms{}", calls, g_hits.load(),
        g_computing_microseconds.load() / 1000, g_decrypt_calls.load(), g_decrypt_bytes.load() >> 20, g_decrypt_microseconds.load() / 1000, g_verify ? std::format(" (verify mode: {} wrong results)", g_mismatches.load()) : "");
}
} // namespace ptdlss
