// SPDX-License-Identifier: MIT
// PhoneCam DirectShow source filter. Derived from tshino/softcam (MIT, see ../../LICENSE-softcam).
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <baseclasses/streams.h>

#include "../shared/FrameBuffer.h"
#include "../shared/Misc.h"

namespace pcam {

constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 720;
constexpr float kDefaultFramerate = 30.0f;

class PhoneCamFilter : public CSource, public IAMStreamConfig
{
public:
    static CUnknown* CreateInstance(LPUNKNOWN lpunk, const GUID& clsid, HRESULT* phr);

    DECLARE_IUNKNOWN
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, __deref_out void** ppv) override;

    // IAMStreamConfig
    HRESULT STDMETHODCALLTYPE SetFormat(AM_MEDIA_TYPE* mt) override;
    HRESULT STDMETHODCALLTYPE GetFormat(AM_MEDIA_TYPE** out_pmt) override;
    HRESULT STDMETHODCALLTYPE GetNumberOfCapabilities(int* out_count, int* out_size) override;
    HRESULT STDMETHODCALLTYPE GetStreamCaps(int index, AM_MEDIA_TYPE** out_pmt, BYTE* out_scc) override;

    /// Sizes offered to applications; the preferred one (sender's or default) comes first.
    /// After SetFormat only the chosen size is offered.
    std::vector<std::pair<int, int>> sizes() const;
    float framerate() const;
    bool offers(int width, int height) const;
    /// Remembers the application's choice. fps <= 0 keeps the current rate.
    void choose(int width, int height, float fps);
    /// Stream time of the running graph; false when there is no clock or it is not running.
    bool streamTime(REFERENCE_TIME* out);

private:
    mutable CCritSec    m_critsec;
    int                 m_pref_width;
    int                 m_pref_height;
    float               m_framerate;
    bool                m_chosen = false;

    PhoneCamFilter(LPUNKNOWN lpunk, const GUID& clsid, HRESULT* phr);
};

class PhoneCamStream : public CSourceStream, public IKsPropertySet, public IAMStreamConfig
{
public:
    PhoneCamStream(HRESULT* phr, PhoneCamFilter* pParent, LPCWSTR pPinName);
    ~PhoneCamStream();

    DECLARE_IUNKNOWN
    STDMETHODIMP NonDelegatingQueryInterface(REFIID riid, __deref_out void** ppv) override;

    // CBasePin
    STDMETHODIMP Notify(IBaseFilter* pSender, Quality q) override;

    // CBaseOutputPin
    HRESULT DecideBufferSize(IMemAllocator* pIMemAlloc, ALLOCATOR_PROPERTIES* pProperties) override;

    // CSourceStream
    HRESULT FillBuffer(IMediaSample* pms) override;
    HRESULT GetMediaType(int iPosition, CMediaType* pMediaType) override;
    HRESULT CheckMediaType(const CMediaType* pMediaType) override;
    HRESULT OnThreadCreate() override;
    HRESULT OnThreadDestroy() override;

    // IKsPropertySet
    HRESULT STDMETHODCALLTYPE Set(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData,
                                  DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData) override;
    HRESULT STDMETHODCALLTYPE Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID pInstanceData,
                                  DWORD cbInstanceData, LPVOID pPropData, DWORD cbPropData,
                                  DWORD* pcbReturned) override;
    HRESULT STDMETHODCALLTYPE QuerySupported(REFGUID guidPropSet, DWORD dwPropID,
                                             DWORD* pTypeSupport) override;

    // IAMStreamConfig
    HRESULT STDMETHODCALLTYPE SetFormat(AM_MEDIA_TYPE* mt) override;
    HRESULT STDMETHODCALLTYPE GetFormat(AM_MEDIA_TYPE** out_pmt) override;
    HRESULT STDMETHODCALLTYPE GetNumberOfCapabilities(int* out_count, int* out_size) override;
    HRESULT STDMETHODCALLTYPE GetStreamCaps(int index, AM_MEDIA_TYPE** out_pmt, BYTE* out_scc) override;

private:
    PhoneCamFilter* parent() { return static_cast<PhoneCamFilter*>(m_pFilter); }

    // Source handling (called from the streaming thread only).
    void    closeSource();
    void    pollSource(int dw, int dh);          // opens/refreshes; sets m_have_picture and m_dib
    bool    waitForPicture(int dw, int dh);      // paces; returns true if a live picture is in m_dib
    bool    topDown() const;

    CCritSec                    m_critsec;
    FrameBuffer                 m_fb;            // opened by the streaming thread, on demand
    Timer                       m_since_open;
    Timer                       m_since_new;     // time since the last new frame arrived
    Timer                       m_since_delivery;
    Timer                       m_since_reopen;
    Timer                       m_clock;
    uint64_t                    m_last_counter = 0;
    bool                        m_have_picture = false;
    bool                        m_started = false;
    bool                        m_open_now = true;     // skip the reopen throttle once
    std::vector<std::uint8_t>   m_src;           // top-down BGR24 snapshot
    std::vector<std::uint8_t>   m_dib;           // composed live picture
    std::vector<std::uint8_t>   m_nosource;      // composed "no source" picture
    int                         m_nosource_w = 0, m_nosource_h = 0;
    bool                        m_nosource_top_down = false;
};

} // namespace pcam
