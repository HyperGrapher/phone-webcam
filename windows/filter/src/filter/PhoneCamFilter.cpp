// SPDX-License-Identifier: MIT
// PhoneCam DirectShow source filter. Derived from tshino/softcam (MIT, see ../../LICENSE-softcam).
#include "PhoneCamFilter.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "phonecam/core/image_compose.h"

namespace {

using pcam::kMaxDim;
using pcam::kMinDim;
constexpr float kMinFps = 1.0f;
constexpr float kMaxFps = 120.0f;

AM_MEDIA_TYPE* allocateMediaType()
{
    BYTE* pbFormat = (BYTE*)CoTaskMemAlloc(sizeof(VIDEOINFOHEADER));
    if (!pbFormat)
    {
        return nullptr;
    }
    AM_MEDIA_TYPE* amt = (AM_MEDIA_TYPE*)CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE));
    if (!amt)
    {
        CoTaskMemFree(pbFormat);
        return nullptr;
    }
    std::memset(amt, 0, sizeof(*amt));
    amt->pbFormat = pbFormat;
    return amt;
}

void fillMediaType(AM_MEDIA_TYPE* amt, int width, int height, float framerate)
{
    BYTE* pbFormat = amt->pbFormat;
    if (framerate <= 0.0f)
    {
        framerate = pcam::kDefaultFramerate;
    }
    const float bit_rate = (float)width * (float)height * 24 * framerate;
    const float period = 10 * 1000 * 1000 / framerate;
    const auto image_size = (uint32_t)phonecam::dib_size(width, height);

    VIDEOINFOHEADER* pFormat = (VIDEOINFOHEADER*)pbFormat;
    std::memset(pFormat, 0, sizeof(*pFormat));
    pFormat->dwBitRate = (uint32_t)(std::min)(bit_rate, (float)INT_MAX);
    pFormat->dwBitErrorRate = 0;
    pFormat->AvgTimePerFrame = (LONGLONG)std::round((std::min)(period, (float)LONG_MAX));
    pFormat->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    pFormat->bmiHeader.biWidth = width;
    pFormat->bmiHeader.biHeight = height;
    pFormat->bmiHeader.biPlanes = 1;
    pFormat->bmiHeader.biBitCount = 24;
    pFormat->bmiHeader.biCompression = BI_RGB;
    pFormat->bmiHeader.biSizeImage = image_size;

    amt->majortype = MEDIATYPE_Video;
    amt->subtype = MEDIASUBTYPE_RGB24;
    amt->bFixedSizeSamples = TRUE;
    amt->bTemporalCompression = FALSE;
    amt->lSampleSize = image_size;
    amt->formattype = FORMAT_VideoInfo;
    amt->pUnk = nullptr;
    amt->cbFormat = sizeof(VIDEOINFOHEADER);
    amt->pbFormat = pbFormat;
}

AM_MEDIA_TYPE* makeMediaType(int width, int height, float framerate)
{
    AM_MEDIA_TYPE* amt = allocateMediaType();
    if (!amt)
    {
        return nullptr;
    }
    fillMediaType(amt, width, height, framerate);
    return amt;
}

/// Accepts bottom-up (positive height) and top-down (negative height) RGB24. *out_h is positive.
bool validRgb24(const AM_MEDIA_TYPE* mt, int* out_w, int* out_h)
{
    if (!mt || mt->majortype != MEDIATYPE_Video || mt->subtype != MEDIASUBTYPE_RGB24 ||
        mt->formattype != FORMAT_VideoInfo || !mt->pbFormat || mt->cbFormat < sizeof(VIDEOINFOHEADER))
    {
        return false;
    }
    const VIDEOINFOHEADER* f = (const VIDEOINFOHEADER*)mt->pbFormat;
    if (f->bmiHeader.biBitCount != 24 || f->bmiHeader.biCompression != BI_RGB ||
        f->bmiHeader.biWidth < kMinDim || f->bmiHeader.biWidth > kMaxDim ||
        f->bmiHeader.biHeight == INT_MIN || std::abs(f->bmiHeader.biHeight) < kMinDim ||
        std::abs(f->bmiHeader.biHeight) > kMaxDim)
    {
        return false;
    }
    const int w = f->bmiHeader.biWidth;
    const int h = std::abs(f->bmiHeader.biHeight);
    // biSizeImage may be 0 for BI_RGB; anything else must hold the whole padded picture.
    if (f->bmiHeader.biSizeImage != 0 && f->bmiHeader.biSizeImage < phonecam::dib_size(w, h))
    {
        return false;
    }
    *out_w = w;
    *out_h = h;
    return true;
}

const std::pair<int, int> kStandardSizes[] = {
    {1280, 720}, {1920, 1080}, {640, 480}, {960, 540}, {640, 360}, {1280, 960}, {320, 240},
};

} // namespace

namespace pcam {

// ---------------------------------------------------------------------------------------------
// Filter
// ---------------------------------------------------------------------------------------------

CUnknown* PhoneCamFilter::CreateInstance(LPUNKNOWN lpunk, const GUID& clsid, HRESULT* phr)
{
    return new PhoneCamFilter(lpunk, clsid, phr);
}

PhoneCamFilter::PhoneCamFilter(LPUNKNOWN lpunk, const GUID& clsid, HRESULT* phr) :
    CSource(NAME("PhoneCam"), lpunk, clsid),
    m_pref_width(kDefaultWidth),
    m_pref_height(kDefaultHeight),
    m_framerate(kDefaultFramerate)
{
    // The tray app (sender) may already be running: use its configured format as the preferred one.
    int w = 0, h = 0;
    float fps = 0;
    if (FrameBuffer::peekFormat(&w, &h, &fps) && w <= kMaxDim && h <= kMaxDim)
    {
        m_pref_width = w;
        m_pref_height = h;
        if (fps >= kMinFps && fps <= kMaxFps)
        {
            m_framerate = fps;
        }
    }
    // The constructor registers the pin with this filter (CSource::AddPin).
    (void)new PhoneCamStream(phr, this, L"PhoneCam");
}

STDMETHODIMP PhoneCamFilter::NonDelegatingQueryInterface(REFIID riid, __deref_out void** ppv)
{
    if (riid == IID_IAMStreamConfig)
    {
        return GetInterface(static_cast<IAMStreamConfig*>(this), ppv);
    }
    return CSource::NonDelegatingQueryInterface(riid, ppv);
}

std::vector<std::pair<int, int>> PhoneCamFilter::sizes() const
{
    CAutoLock lock(&m_critsec);
    std::vector<std::pair<int, int>> v;
    v.emplace_back(m_pref_width, m_pref_height);
    if (m_chosen)
    {
        return v;
    }
    for (const auto& s : kStandardSizes)
    {
        if (std::find(v.begin(), v.end(), s) == v.end())
        {
            v.push_back(s);
        }
    }
    return v;
}

float PhoneCamFilter::framerate() const
{
    CAutoLock lock(&m_critsec);
    return m_framerate;
}

bool PhoneCamFilter::offers(int width, int height) const
{
    CAutoLock lock(&m_critsec);
    return !m_chosen || (width == m_pref_width && height == m_pref_height);
}

void PhoneCamFilter::choose(int width, int height, float fps)
{
    CAutoLock lock(&m_critsec);
    m_pref_width = width;
    m_pref_height = height;
    if (fps > 0.0f)
    {
        m_framerate = (std::max)(kMinFps, (std::min)(kMaxFps, fps));
    }
    m_chosen = true;
}

bool PhoneCamFilter::streamTime(REFERENCE_TIME* out)
{
    CRefTime time;
    if (m_State != State_Running || FAILED(StreamTime(time)))
    {
        return false;
    }
    *out = time;
    return true;
}

HRESULT PhoneCamFilter::SetFormat(AM_MEDIA_TYPE* mt)
{
    // The one pin does the work: it knows whether it is connected.
    return static_cast<PhoneCamStream*>(GetPin(0))->SetFormat(mt);
}

HRESULT PhoneCamFilter::GetFormat(AM_MEDIA_TYPE** out_pmt)
{
    return static_cast<PhoneCamStream*>(GetPin(0))->GetFormat(out_pmt);
}

HRESULT PhoneCamFilter::GetNumberOfCapabilities(int* out_count, int* out_size)
{
    if (!out_count || !out_size)
    {
        return E_POINTER;
    }
    *out_count = (int)sizes().size();
    *out_size = sizeof(VIDEO_STREAM_CONFIG_CAPS);
    return S_OK;
}

HRESULT PhoneCamFilter::GetStreamCaps(int index, AM_MEDIA_TYPE** out_pmt, BYTE* out_scc)
{
    if (!out_pmt || !out_scc)
    {
        return E_POINTER;
    }
    const auto list = sizes();
    if (index < 0 || index >= (int)list.size())
    {
        return S_FALSE;
    }
    const int w = list[(size_t)index].first;
    const int h = list[(size_t)index].second;
    AM_MEDIA_TYPE* mt = makeMediaType(w, h, framerate());
    if (!mt)
    {
        return E_OUTOFMEMORY;
    }
    *out_pmt = mt;
    std::memset(out_scc, 0, sizeof(VIDEO_STREAM_CONFIG_CAPS));
    VIDEOINFOHEADER* format = (VIDEOINFOHEADER*)mt->pbFormat;
    VIDEO_STREAM_CONFIG_CAPS* scc = (VIDEO_STREAM_CONFIG_CAPS*)out_scc;
    scc->guid = FORMAT_VideoInfo;
    scc->InputSize = SIZE{w, h};
    scc->MinCroppingSize = SIZE{w, h};
    scc->MaxCroppingSize = SIZE{w, h};
    scc->CropGranularityX = 1;
    scc->CropGranularityY = 1;
    scc->CropAlignX = 1;
    scc->CropAlignY = 1;
    scc->MinOutputSize = SIZE{w, h};
    scc->MaxOutputSize = SIZE{w, h};
    scc->OutputGranularityX = 1;
    scc->OutputGranularityY = 1;
    scc->MinFrameInterval = format->AvgTimePerFrame;
    scc->MaxFrameInterval = format->AvgTimePerFrame;
    scc->MinBitsPerSecond = (LONG)format->dwBitRate;
    scc->MaxBitsPerSecond = (LONG)format->dwBitRate;
    return S_OK;
}

// ---------------------------------------------------------------------------------------------
// Stream
// ---------------------------------------------------------------------------------------------

PhoneCamStream::PhoneCamStream(HRESULT* phr, PhoneCamFilter* pParent, LPCWSTR pPinName) :
    CSourceStream(NAME("PhoneCam Stream"), phr, pParent, pPinName)
{
}

PhoneCamStream::~PhoneCamStream()
{
}

STDMETHODIMP PhoneCamStream::NonDelegatingQueryInterface(REFIID riid, __deref_out void** ppv)
{
    if (riid == IID_IKsPropertySet)
    {
        return GetInterface(static_cast<IKsPropertySet*>(this), ppv);
    }
    if (riid == IID_IAMStreamConfig)
    {
        return GetInterface(static_cast<IAMStreamConfig*>(this), ppv);
    }
    return CSourceStream::NonDelegatingQueryInterface(riid, ppv);
}

void PhoneCamStream::closeSource()
{
    m_fb.release();
    m_have_picture = false;
    m_last_counter = 0;
}

void PhoneCamStream::pollSource(int dw, int dh)
{
    // (Re)open the shared buffer at most four times a second while the sender is away.
    if (!m_fb)
    {
        if (!m_open_now && m_since_reopen.get() < 0.25f)
        {
            return;
        }
        m_open_now = false;
        m_since_reopen.reset();
        FrameBuffer fb = FrameBuffer::open();
        if (!fb)
        {
            return;
        }
        m_fb = fb;
        m_since_open.reset();
        m_last_counter = 0;
        m_since_new.reset();
    }
    if (!m_fb.active() || (m_since_open.get() > 0.6f && !m_fb.senderAlive()))
    {
        closeSource();  // sender closed or died: let go so a new sender can take over the memory
        return;
    }
    const uint64_t counter = m_fb.frameCounter();
    if (counter == m_last_counter)
    {
        return;
    }
    int sw = 0, sh = 0;
    if (!m_fb.format(&sw, &sh))    // only sizes up to kMaxDim that fit the mapping
    {
        return;
    }
    try
    {
        m_src.resize((size_t)3 * (size_t)sw * (size_t)sh);
        m_dib.resize(phonecam::dib_size(dw, dh));
        int w = 0, h = 0;
        uint64_t c = 0;
        if (!m_fb.snapshot(m_src.data(), m_src.size(), &w, &h, &c) || w != sw || h != sh)
        {
            return;  // the sender changed format between the calls; try again on the next poll
        }
        m_last_counter = c;
        m_since_new.reset();
        phonecam::compose_dib(m_src.data(), w, h, m_dib.data(), dw, dh, topDown());
        m_have_picture = true;
    }
    catch (const std::bad_alloc&)
    {
        m_have_picture = false;    // never let an exception out into the host program
    }
}

bool PhoneCamStream::topDown() const
{
    const VIDEOINFOHEADER* vih = (const VIDEOINFOHEADER*)m_mt.Format();
    return vih && vih->bmiHeader.biHeight < 0;
}

bool PhoneCamStream::waitForPicture(int dw, int dh)
{
    const float interval = 1.0f / (std::max)(parent()->framerate(), 1.0f);
    uint64_t seen = m_last_counter;
    for (;;)
    {
        pollSource(dw, dh);
        const float since = m_since_delivery.get();
        const bool fresh = m_have_picture && m_since_new.get() < 1.0f;
        const bool is_new = fresh && m_last_counter != seen;
        // When to give up waiting: no source = steady pace; a new frame = deliver as soon as
        // it arrives; a late source = repeat the last picture.
        const float deadline = !fresh ? interval : (is_new ? 0.4f * interval : 1.5f * interval);
        if (since >= deadline) { break; }
        const unsigned wait_ms = (std::max)(1u, (unsigned)((deadline - since) * 1000.0f));
        if (m_fb && !is_new)
        {
            m_fb.waitForFrame(m_last_counter, wait_ms);
        }
        else
        {
            Sleep(wait_ms);
        }
    }
    m_since_delivery.reset();
    return m_have_picture && m_since_new.get() < 1.0f;
}

HRESULT PhoneCamStream::FillBuffer(IMediaSample* pms)
{
    CheckPointer(pms, E_POINTER);
    BYTE* pData = nullptr;
    pms->GetPointer(&pData);
    const long len = pms->GetSize();
    const VIDEOINFOHEADER* vih = (const VIDEOINFOHEADER*)m_mt.Format();
    if (!vih || !pData)
    {
        return E_UNEXPECTED;
    }
    const int dw = vih->bmiHeader.biWidth;
    const int dh = std::abs(vih->bmiHeader.biHeight);
    const size_t need = phonecam::dib_size(dw, dh);
    if ((size_t)len < need)
    {
        return E_FAIL;
    }

    const bool live = waitForPicture(dw, dh);
    if (live)
    {
        std::memcpy(pData, m_dib.data(), need);
    }
    else
    {
        if (m_nosource.size() != need || m_nosource_w != dw || m_nosource_h != dh ||
            m_nosource_top_down != topDown())
        {
            std::vector<std::uint8_t> top_down((size_t)3 * (size_t)dw * (size_t)dh);
            phonecam::render_no_source(top_down.data(), dw, dh);
            m_nosource.assign(need, 0);
            phonecam::compose_dib(top_down.data(), dw, dh, m_nosource.data(), dw, dh, topDown());
            m_nosource_top_down = topDown();
            m_nosource_w = dw;
            m_nosource_h = dh;
        }
        std::memcpy(pData, m_nosource.data(), need);
    }
    pms->SetActualDataLength((long)need);

    // Time stamps are stream time (reference clock minus the graph's start time); without a
    // running reference clock, the time since the thread started.
    const REFERENCE_TIME frame = (REFERENCE_TIME)(10000000.0f / (std::max)(parent()->framerate(), 1.0f));
    REFERENCE_TIME start = 0;
    if (!parent()->streamTime(&start))
    {
        start = (REFERENCE_TIME)(m_clock.get() * 10000000.0);
    }
    REFERENCE_TIME end = start + frame;
    pms->SetTime(&start, &end);
    pms->SetSyncPoint(TRUE);
    pms->SetDiscontinuity(!m_started);
    m_started = true;
    return NOERROR;
}

STDMETHODIMP PhoneCamStream::Notify(IBaseFilter*, Quality)
{
    return NOERROR;  // a live camera keeps its frame rate regardless of renderer quality messages
}

HRESULT PhoneCamStream::GetMediaType(int iPosition, CMediaType* pmt)
{
    CheckPointer(pmt, E_POINTER);
    if (iPosition < 0)
    {
        return E_INVALIDARG;
    }
    const auto list = parent()->sizes();
    if (iPosition >= (int)list.size())
    {
        return VFW_S_NO_MORE_ITEMS;
    }
    VIDEOINFOHEADER* pvi = (VIDEOINFOHEADER*)pmt->AllocFormatBuffer(sizeof(VIDEOINFOHEADER));
    if (!pvi)
    {
        return E_OUTOFMEMORY;
    }
    fillMediaType(pmt, list[(size_t)iPosition].first, list[(size_t)iPosition].second,
                  parent()->framerate());
    return NOERROR;
}

HRESULT PhoneCamStream::CheckMediaType(const CMediaType* pmt)
{
    CheckPointer(pmt, E_POINTER);
    int w = 0, h = 0;
    if (!validRgb24(pmt, &w, &h) || !parent()->offers(w, h))
    {
        return VFW_E_TYPE_NOT_ACCEPTED;
    }
    return NOERROR;
}

HRESULT PhoneCamStream::DecideBufferSize(IMemAllocator* pAlloc, ALLOCATOR_PROPERTIES* pProperties)
{
    CheckPointer(pAlloc, E_POINTER);
    CheckPointer(pProperties, E_POINTER);
    CAutoLock lock(m_pFilter->pStateLock());
    VIDEOINFO* pvi = (VIDEOINFO*)m_mt.Format();
    if (!pvi)
    {
        return E_UNEXPECTED;
    }
    pProperties->cBuffers = 2;
    pProperties->cbBuffer = (long)phonecam::dib_size(pvi->bmiHeader.biWidth,
                                                     std::abs(pvi->bmiHeader.biHeight));
    ALLOCATOR_PROPERTIES actual;
    HRESULT hr = pAlloc->SetProperties(pProperties, &actual);
    if (FAILED(hr))
    {
        return hr;
    }
    if (actual.cbBuffer < pProperties->cbBuffer)
    {
        return E_FAIL;
    }
    return NOERROR;
}

HRESULT PhoneCamStream::OnThreadCreate()
{
    m_clock.reset();
    m_since_delivery.reset();
    m_since_reopen.reset();
    m_open_now = true;  // allow an immediate first open attempt
    m_started = false;
    m_have_picture = false;
    return NOERROR;
}

HRESULT PhoneCamStream::OnThreadDestroy()
{
    closeSource();
    return NOERROR;
}

HRESULT PhoneCamStream::Set(REFGUID, DWORD, LPVOID, DWORD, LPVOID, DWORD)
{
    return E_NOTIMPL;
}

HRESULT PhoneCamStream::Get(REFGUID guidPropSet, DWORD dwPropID, LPVOID, DWORD, LPVOID pPropData,
                            DWORD cbPropData, DWORD* pcbReturned)
{
    if (guidPropSet != AMPROPSETID_Pin)
    {
        return E_PROP_SET_UNSUPPORTED;
    }
    if (dwPropID != AMPROPERTY_PIN_CATEGORY)
    {
        return E_PROP_ID_UNSUPPORTED;
    }
    if (pPropData == nullptr && pcbReturned == nullptr)
    {
        return E_POINTER;
    }
    if (pcbReturned)
    {
        *pcbReturned = sizeof(GUID);
    }
    if (pPropData)
    {
        if (cbPropData < sizeof(GUID))
        {
            return E_UNEXPECTED;
        }
        *(GUID*)pPropData = PIN_CATEGORY_CAPTURE;
    }
    return S_OK;
}

HRESULT PhoneCamStream::QuerySupported(REFGUID guidPropSet, DWORD dwPropID, DWORD* pTypeSupport)
{
    if (guidPropSet != AMPROPSETID_Pin)
    {
        return E_PROP_SET_UNSUPPORTED;
    }
    if (dwPropID != AMPROPERTY_PIN_CATEGORY)
    {
        return E_PROP_ID_UNSUPPORTED;
    }
    if (pTypeSupport)
    {
        *pTypeSupport = KSPROPERTY_SUPPORT_GET;
    }
    return S_OK;
}

HRESULT PhoneCamStream::SetFormat(AM_MEDIA_TYPE* mt)
{
    if (!mt)
    {
        return E_POINTER;
    }
    int w = 0, h = 0;
    if (!validRgb24(mt, &w, &h))
    {
        return VFW_E_INVALIDMEDIATYPE;
    }
    const VIDEOINFOHEADER* vih = (const VIDEOINFOHEADER*)mt->pbFormat;
    const float fps = vih->AvgTimePerFrame > 0 ? 10000000.0f / (float)vih->AvgTimePerFrame : 0.0f;

    CAutoLock lock(m_pFilter->pStateLock());
    if (!IsConnected())
    {
        parent()->choose(w, h, fps);
        return S_OK;
    }
    // Connected: only a stopped graph can switch, and only to a type the other side takes.
    IFilterGraph* graph = m_pFilter->GetFilterGraph();
    if (!m_pFilter->IsStopped() || !graph || GetConnected()->QueryAccept(mt) != S_OK)
    {
        return VFW_E_WRONG_STATE;
    }
    parent()->choose(w, h, fps);
    return graph->Reconnect(this);
}

HRESULT PhoneCamStream::GetFormat(AM_MEDIA_TYPE** out_pmt)
{
    if (!out_pmt)
    {
        return E_POINTER;
    }
    CAutoLock lock(m_pFilter->pStateLock());
    if (IsConnected())
    {
        *out_pmt = CreateMediaType(&m_mt);
    }
    else
    {
        const auto size = parent()->sizes().front();
        *out_pmt = makeMediaType(size.first, size.second, parent()->framerate());
    }
    return *out_pmt ? S_OK : E_OUTOFMEMORY;
}

HRESULT PhoneCamStream::GetNumberOfCapabilities(int* out_count, int* out_size)
{
    return parent()->GetNumberOfCapabilities(out_count, out_size);
}

HRESULT PhoneCamStream::GetStreamCaps(int index, AM_MEDIA_TYPE** out_pmt, BYTE* out_scc)
{
    return parent()->GetStreamCaps(index, out_pmt, out_scc);
}

} // namespace pcam
