// SPDX-License-Identifier: MIT
// COM registration and entry points of the PhoneCam camera filter.
// Derived from tshino/softcam (MIT, see ../../LICENSE-softcam).
#include <olectl.h>
#include <initguid.h>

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

STDAPI DllRegisterServer()
{
    HRESULT hr = AMovieDllRegisterServer2(TRUE);
    if (FAILED(hr))
    {
        return hr;
    }
    hr = CoInitialize(nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    do
    {
        IFilterMapper2* pFM2 = nullptr;
        hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IFilterMapper2, (void**)&pFM2);
        if (FAILED(hr))
        {
            break;
        }
        pFM2->UnregisterFilter(&CLSID_VideoInputDeviceCategory, 0, FILTER_CLASSID);
        hr = pFM2->RegisterFilter(FILTER_CLASSID, FILTER_NAME, 0, &CLSID_VideoInputDeviceCategory,
                                  FILTER_NAME, &s_reg_filter2);
        pFM2->Release();
    } while (0);
    CoFreeUnusedLibraries();
    CoUninitialize();
    return hr;
}

STDAPI DllUnregisterServer()
{
    HRESULT hr = AMovieDllRegisterServer2(FALSE);
    if (FAILED(hr))
    {
        return hr;
    }
    hr = CoInitialize(nullptr);
    if (FAILED(hr))
    {
        return hr;
    }
    do
    {
        IFilterMapper2* pFM2 = nullptr;
        hr = CoCreateInstance(CLSID_FilterMapper2, nullptr, CLSCTX_INPROC_SERVER,
                              IID_IFilterMapper2, (void**)&pFM2);
        if (FAILED(hr))
        {
            break;
        }
        hr = pFM2->UnregisterFilter(&CLSID_VideoInputDeviceCategory, FILTER_NAME, FILTER_CLASSID);
        pFM2->Release();
    } while (0);
    CoFreeUnusedLibraries();
    CoUninitialize();
    return hr;
}

extern "C" BOOL WINAPI DllEntryPoint(HINSTANCE, ULONG, LPVOID);

BOOL APIENTRY DllMain(HANDLE hModule, DWORD dwReason, LPVOID lpReserved)
{
    return DllEntryPoint((HINSTANCE)(hModule), dwReason, lpReserved);
}
