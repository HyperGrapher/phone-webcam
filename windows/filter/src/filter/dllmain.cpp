// SPDX-License-Identifier: MIT
// COM registration and entry points of the PhoneCam camera filter.
// Derived from tshino/softcam (MIT, see ../../LICENSE-softcam).
#include <olectl.h>
#include <initguid.h>

#include <string>

#include "PhoneCamFilter.h"

// {D9CE2A4D-D6D3-4F7C-9B73-5E262521EF68}
DEFINE_GUID(CLSID_PhoneCamFilter,
0xd9ce2a4d, 0xd6d3, 0x4f7c, 0x9b, 0x73, 0x5e, 0x26, 0x25, 0x21, 0xef, 0x68);

namespace {

const wchar_t FILTER_NAME[] = L"PhoneCam";
const GUID& FILTER_CLASSID = CLSID_PhoneCamFilter;

const AMOVIESETUP_MEDIATYPE s_pin_types[] =
{
    { &MEDIATYPE_Video, &MEDIASUBTYPE_NULL }
};

const AMOVIESETUP_PIN s_pins[] =
{
    {
        const_cast<LPWSTR>(L"Output"),
        FALSE,      // rendered
        TRUE,       // output
        FALSE,      // zero pins allowed
        FALSE,      // many allowed
        &CLSID_NULL,
        NULL,
        1,
        s_pin_types
    }
};

const REGFILTER2 s_reg_filter2 =
{
    1,
    MERIT_DO_NOT_USE,
    1,
    s_pins
};

CUnknown* WINAPI CreatePhoneCamInstance(LPUNKNOWN lpunk, HRESULT* phr)
{
    return pcam::PhoneCamFilter::CreateInstance(lpunk, FILTER_CLASSID, phr);
}

} // namespace

CFactoryTemplate g_Templates[] =
{
    { FILTER_NAME, &FILTER_CLASSID, &CreatePhoneCamInstance, NULL, nullptr }
};
int g_cTemplates = sizeof(g_Templates) / sizeof(g_Templates[0]);

namespace {

std::wstring clsidKey()
{
    wchar_t clsid[40] = {};
    StringFromGUID2(FILTER_CLASSID, clsid, 40);
    return std::wstring(L"CLSID\\") + clsid;
}

LONG setString(const std::wstring& key, const wchar_t* name, const std::wstring& value)
{
    HKEY h = nullptr;
    LONG r = RegCreateKeyExW(HKEY_CLASSES_ROOT, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr);
    if (r != ERROR_SUCCESS)
    {
        return r;
    }
    r = RegSetValueExW(h, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(h);
    return r;
}

// Written by hand rather than with AMovieDllRegisterServer2, which stores the ANSI path.
HRESULT registerComServer()
{
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(g_hInst, path, 32768);
    if (length == 0 || length >= 32768)
    {
        return E_FAIL;
    }
    const std::wstring key = clsidKey();
    LONG r = setString(key, nullptr, FILTER_NAME);
    if (r == ERROR_SUCCESS) r = setString(key + L"\\InprocServer32", nullptr, path);
    if (r == ERROR_SUCCESS) r = setString(key + L"\\InprocServer32", L"ThreadingModel", L"Both");
    return HRESULT_FROM_WIN32(r);
}

HRESULT unregisterComServer()
{
    const LONG r = RegDeleteTreeW(HKEY_CLASSES_ROOT, clsidKey().c_str());
    return r == ERROR_FILE_NOT_FOUND ? S_OK : HRESULT_FROM_WIN32(r);
}

/// Adds or removes the entry in the video input device category.
HRESULT setCameraCategory(bool add)
{
    HRESULT hr = CoInitialize(nullptr);
    const bool uninit = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
    {
        return hr;
    }
    IFilterMapper2* pFM2 = nullptr;
    hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                          IID_IFilterMapper2, (void**)&pFM2);
    if (SUCCEEDED(hr))
    {
        const HRESULT removed =
            pFM2->UnregisterFilter(&CLSID_VideoInputDeviceCategory, FILTER_NAME, FILTER_CLASSID);
        if (add)
        {
            hr = pFM2->RegisterFilter(FILTER_CLASSID, FILTER_NAME, 0, &CLSID_VideoInputDeviceCategory,
                                      FILTER_NAME, &s_reg_filter2);
        }
        else
        {
            hr = removed == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ? S_OK : removed;
        }
        pFM2->Release();
    }
    CoFreeUnusedLibraries();
    if (uninit)
    {
        CoUninitialize();
    }
    return hr;
}

} // namespace

STDAPI DllRegisterServer()
{
    HRESULT hr = registerComServer();
    if (SUCCEEDED(hr))
    {
        hr = setCameraCategory(true);
    }
    if (FAILED(hr))
    {
        unregisterComServer();    // no half-registered camera
    }
    return hr;
}

STDAPI DllUnregisterServer()
{
    // Both steps run even if one fails; the first failure is reported.
    const HRESULT category = setCameraCategory(false);
    const HRESULT com = unregisterComServer();
    return FAILED(category) ? category : com;
}

extern "C" BOOL WINAPI DllEntryPoint(HINSTANCE, ULONG, LPVOID);

BOOL APIENTRY DllMain(HANDLE hModule, DWORD dwReason, LPVOID lpReserved)
{
    return DllEntryPoint((HINSTANCE)(hModule), dwReason, lpReserved);
}
