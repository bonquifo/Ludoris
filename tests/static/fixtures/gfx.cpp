// Self-owned PE fixture for the static-inspection tests. It is never executed: the tests only read its import table.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>

int main(int argc, char**) {
    if (argc > 1000) {   // unreachable in practice; keeps the imports in the binary
        IDXGIFactory4* factory = nullptr;
        CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        ID3D12Device* device = nullptr;
        D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
        void* p = HeapAlloc(GetProcessHeap(), 0, 64);
        void* v = VirtualAlloc(nullptr, 4096, MEM_COMMIT, PAGE_READWRITE);
        char buf[16];
        DWORD n = 0;
        HANDLE f = CreateFile2(L"x", GENERIC_READ, 0, OPEN_EXISTING, nullptr);
        ReadFile(f, buf, sizeof buf, &n, nullptr);
        SRWLOCK lock = SRWLOCK_INIT;
        AcquireSRWLockExclusive(&lock);
        WaitForSingleObject(f, 10);
        return p != nullptr && v != nullptr;
    }
    return 0;
}
