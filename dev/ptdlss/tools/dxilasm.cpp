// dxilasm <in.ll> <out.dxil>: assembles DXIL assembly (as `dxc -dumpbin` prints it) into a DXIL container and signs
// it with the validator, using the Windows SDK's dxcompiler.dll and dxil.dll (next to this program or on PATH).
// Used to patch a game's compiled shader: dumpbin, edit the text, dxilasm, load the result in place of the original.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include <dxcapi.h>

#pragma comment(lib, "ole32.lib")

template <typename T> void release(T*& p) {
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

static void print_errors(IDxcOperationResult* result) {
    IDxcBlobEncoding* errors{};

    if (SUCCEEDED(result->GetErrorBuffer(&errors)) && errors != nullptr && errors->GetBufferSize() > 0) {
        fwrite(errors->GetBufferPointer(), 1, errors->GetBufferSize(), stderr);
        fputc('\n', stderr);
    }

    release(errors);
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: dxilasm <in.ll> <out.dxil>\n");
        return 2;
    }

    std::ifstream in{argv[1], std::ios::binary};
    const std::string text{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};

    if (text.empty()) {
        fprintf(stderr, "dxilasm: cannot read %s\n", argv[1]);
        return 1;
    }

    const auto compiler = LoadLibraryA("dxcompiler.dll");
    const auto validator_dll = LoadLibraryA("dxil.dll");
    const auto create_compiler = compiler != nullptr ? (DxcCreateInstanceProc)GetProcAddress(compiler, "DxcCreateInstance") : nullptr;
    const auto create_validator = validator_dll != nullptr ? (DxcCreateInstanceProc)GetProcAddress(validator_dll, "DxcCreateInstance") : nullptr;

    if (create_compiler == nullptr || create_validator == nullptr) {
        fprintf(stderr, "dxilasm: dxcompiler.dll and dxil.dll are needed\n");
        return 1;
    }

    IDxcLibrary* library{};
    IDxcAssembler* assembler{};
    IDxcValidator* validator{};
    IDxcBlobEncoding* source{};
    IDxcOperationResult* assembled{};
    IDxcBlob* container{};
    IDxcOperationResult* validated{};
    int code = 1;

    if (FAILED(create_compiler(CLSID_DxcLibrary, IID_PPV_ARGS(&library))) || FAILED(create_compiler(CLSID_DxcAssembler, IID_PPV_ARGS(&assembler))) ||
        FAILED(create_validator(CLSID_DxcValidator, IID_PPV_ARGS(&validator)))) {
        fprintf(stderr, "dxilasm: cannot create the DXC objects\n");
    } else if (FAILED(library->CreateBlobWithEncodingFromPinned(text.data(), (UINT32)text.size(), CP_UTF8, &source)) ||
               FAILED(assembler->AssembleToContainer(source, &assembled))) {
        fprintf(stderr, "dxilasm: assembling failed\n");
    } else {
        HRESULT status{};
        assembled->GetStatus(&status);

        if (FAILED(status) || FAILED(assembled->GetResult(&container)) || container == nullptr) {
            fprintf(stderr, "dxilasm: assembling failed:\n");
            print_errors(assembled);
        } else if (FAILED(validator->Validate(container, DxcValidatorFlags_InPlaceEdit, &validated))) {
            fprintf(stderr, "dxilasm: validation could not run\n");
        } else {
            validated->GetStatus(&status);

            if (FAILED(status)) {
                fprintf(stderr, "dxilasm: validation failed:\n");
                print_errors(validated);
            } else {
                std::ofstream{argv[2], std::ios::binary}.write((const char*)container->GetBufferPointer(), (std::streamsize)container->GetBufferSize());
                printf("dxilasm: wrote %s (%zu bytes, signed)\n", argv[2], (size_t)container->GetBufferSize());
                code = 0;
            }
        }
    }

    release(validated);
    release(container);
    release(assembled);
    release(source);
    release(validator);
    release(assembler);
    release(library);
    return code;
}
