#include "AudioEngine.h"
#include "resource.h"

#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>
#include <cstring>
#include <cmath>

// Dedicated COM sink for IMMNotificationClient
class AudioEngine::NotificationSink final : public IMMNotificationClient {
public:
    explicit NotificationSink(AudioEngine* owner) : m_refCount(1), m_owner(owner) {}
    void Detach() { m_owner = nullptr; }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = static_cast<ULONG>(InterlockedDecrement(&m_refCount));
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, VOID** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState) override {
        if (m_owner) m_owner->OnDeviceStateChanged(pwstrDeviceId, dwNewState);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR pwstrDeviceId) override {
        if (m_owner) m_owner->OnDeviceAdded(pwstrDeviceId);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR pwstrDeviceId) override {
        if (m_owner) m_owner->OnDeviceRemoved(pwstrDeviceId);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR pwstrDefaultDeviceId) override {
        if (m_owner) m_owner->OnDefaultDeviceChanged(flow, role, pwstrDefaultDeviceId);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR pwstrDeviceId, const PROPERTYKEY key) override {
        if (m_owner) m_owner->OnPropertyValueChanged(pwstrDeviceId, key);
        return S_OK;
    }

private:
    LONG m_refCount;
    AudioEngine* m_owner;
};

// Dedicated COM sink for IAudioEndpointVolumeCallback
class AudioEngine::VolumeCallbackSink final : public IAudioEndpointVolumeCallback {
public:
    explicit VolumeCallbackSink(AudioEngine* owner) : m_refCount(1), m_owner(owner) {}
    void Detach() { m_owner = nullptr; }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG ref = static_cast<ULONG>(InterlockedDecrement(&m_refCount));
        if (ref == 0) delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, VOID** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioEndpointVolumeCallback)) {
            *ppv = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override {
        if (!pNotify) return E_INVALIDARG;
        if (m_owner) m_owner->OnEndpointVolumeNotify(pNotify);
        return S_OK;
    }

private:
    LONG m_refCount;
    AudioEngine* m_owner;
};

AudioEngine::AudioEngine(HWND hwndNotify)
    : m_hwndNotify(hwndNotify)
{
    CoInitialize(nullptr);
    if (FAILED(CoCreateGuid(&m_guidEventContext))) {
        m_guidEventContext = GUID_NULL;
    }

    std::memset(m_masterHistory, 0, sizeof(m_masterHistory));
    std::memset(m_channelHistory, 0, sizeof(m_channelHistory));
    for (uint32_t i = 0; i <= MAX_CHANNELS; ++i) {
        m_savedVol[i] = -1.0f;
        m_channelEnabled[i] = true;
        m_sum[i] = 0.0f;
        m_count[i] = 0;
    }
    for (uint32_t i = 0; i < MAX_CHANNELS; ++i) {
        m_prevChannelVol[i] = -1.0f;
        m_lastSetChannelVol[i] = -1.0f;
    }

    m_pNotifySink = new NotificationSink(this);
    m_pVolumeSink = new VolumeCallbackSink(this);

    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&m_pEnumerator));
    if (SUCCEEDED(hr) && m_pEnumerator) {
        m_pEnumerator->RegisterEndpointNotificationCallback(m_pNotifySink);
    }
}

AudioEngine::~AudioEngine() {
    if (m_pNotifySink) m_pNotifySink->Detach();
    if (m_pVolumeSink) m_pVolumeSink->Detach();

    if (m_pEnumerator && m_pNotifySink) {
        m_pEnumerator->UnregisterEndpointNotificationCallback(m_pNotifySink);
    }

    ReleaseActiveDevice();

    if (m_pDeviceCollection) {
        m_pDeviceCollection->Release();
        m_pDeviceCollection = nullptr;
    }
    if (m_pEnumerator) {
        m_pEnumerator->Release();
        m_pEnumerator = nullptr;
    }
    if (m_pNotifySink) {
        m_pNotifySink->Release();
        m_pNotifySink = nullptr;
    }
    if (m_pVolumeSink) {
        m_pVolumeSink->Release();
        m_pVolumeSink = nullptr;
    }

    CoUninitialize();
}

bool AudioEngine::ReadDeviceFriendlyName(IMMDevice* pDevice, std::wstring& outName) {
    if (!pDevice) return false;
    IPropertyStore* pProps = nullptr;
    HRESULT hr = pDevice->OpenPropertyStore(STGM_READ, &pProps);
    if (FAILED(hr) || !pProps) return false;

    PROPVARIANT varName;
    PropVariantInit(&varName);
    bool ok = false;
    hr = pProps->GetValue(PKEY_Device_FriendlyName, &varName);
    if (SUCCEEDED(hr) && varName.vt == VT_LPWSTR && varName.pwszVal) {
        outName = varName.pwszVal;
        ok = true;
    }
    PropVariantClear(&varName);
    pProps->Release();
    return ok;
}

bool AudioEngine::RefreshDeviceList() {
    if (!m_pEnumerator) {
        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&m_pEnumerator));
        if (FAILED(hr) || !m_pEnumerator) return false;
    }

    IMMDeviceCollection* pCol = nullptr;
    HRESULT hr = m_pEnumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &pCol);
    if (FAILED(hr) || !pCol) return false;

    UINT count = 0;
    hr = pCol->GetCount(&count);
    if (FAILED(hr)) {
        pCol->Release();
        return false;
    }

    if (m_pDeviceCollection) {
        m_pDeviceCollection->Release();
    }
    m_pDeviceCollection = pCol;

    // Update m_selectedDeviceIdx to match current m_pwszDeviceId
    if (m_pwszDeviceId) {
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* pDev = nullptr;
            if (SUCCEEDED(m_pDeviceCollection->Item(i, &pDev)) && pDev) {
                LPWSTR pId = nullptr;
                if (SUCCEEDED(pDev->GetId(&pId)) && pId) {
                    if (wcscmp(pId, m_pwszDeviceId) == 0) {
                        m_selectedDeviceIdx = static_cast<int32_t>(i);
                        CoTaskMemFree(pId);
                        pDev->Release();
                        break;
                    }
                    CoTaskMemFree(pId);
                }
                pDev->Release();
            }
        }
    }
    return true;
}

UINT AudioEngine::GetDeviceCount() const {
    if (!m_pDeviceCollection) return 0;
    UINT count = 0;
    if (FAILED(m_pDeviceCollection->GetCount(&count))) return 0;
    return count;
}

bool AudioEngine::GetDeviceFriendlyName(UINT index, std::wstring& outName) const {
    if (!m_pDeviceCollection) return false;
    UINT count = 0;
    if (FAILED(m_pDeviceCollection->GetCount(&count)) || index >= count) return false;

    IMMDevice* pDev = nullptr;
    if (FAILED(m_pDeviceCollection->Item(index, &pDev)) || !pDev) return false;
    bool ok = ReadDeviceFriendlyName(pDev, outName);
    pDev->Release();
    return ok;
}

void AudioEngine::ReleaseActiveDevice() {
    if (m_pEndpointVolume) {
        if (m_pVolumeSink) {
            m_pEndpointVolume->UnregisterControlChangeNotify(m_pVolumeSink);
        }
        m_pEndpointVolume->Release();
        m_pEndpointVolume = nullptr;
    }
    if (m_pMeterInfo) {
        m_pMeterInfo->Release();
        m_pMeterInfo = nullptr;
    }
    if (m_pDevice) {
        m_pDevice->Release();
        m_pDevice = nullptr;
    }
    if (m_pwszDeviceId) {
        CoTaskMemFree(m_pwszDeviceId);
        m_pwszDeviceId = nullptr;
    }
    m_selectedDeviceIdx = -1;
}

bool AudioEngine::ActivateDevice(IMMDevice* pDevice) {
    if (!pDevice) return false;

    IAudioEndpointVolume* pVol = nullptr;
    IAudioMeterInformation* pMeter = nullptr;

    HRESULT hr = pDevice->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&pVol));
    if (FAILED(hr) || !pVol) {
        if (pVol) pVol->Release();
        return false;
    }
    hr = pDevice->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&pMeter));
    if (FAILED(hr) || !pMeter) {
        pVol->Release();
        if (pMeter) pMeter->Release();
        return false;
    }

    // Release old device (restoring volumes first if enabled)
    if (m_pDevice) {
        if (m_bEnabled) {
            RestoreSavedVolumes();
        }
        ReleaseActiveDevice();
    }

    m_pDevice = pDevice;
    m_pDevice->AddRef();
    m_pEndpointVolume = pVol;
    m_pMeterInfo = pMeter;

    m_pEndpointVolume->RegisterControlChangeNotify(m_pVolumeSink);
    m_pEndpointVolume->GetMute(&m_bMuted);
    RecountEnabledChannels();
    m_pDevice->GetId(&m_pwszDeviceId);

    if (m_bEnabled) {
        SaveCurrentVolumes();
    } else {
        ResetHistory();
    }

    // Find index in device collection
    if (m_pDeviceCollection && m_pwszDeviceId) {
        UINT count = GetDeviceCount();
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* pItem = nullptr;
            if (SUCCEEDED(m_pDeviceCollection->Item(i, &pItem)) && pItem) {
                LPWSTR pId = nullptr;
                if (SUCCEEDED(pItem->GetId(&pId)) && pId) {
                    if (wcscmp(pId, m_pwszDeviceId) == 0) {
                        m_selectedDeviceIdx = static_cast<int32_t>(i);
                        CoTaskMemFree(pId);
                        pItem->Release();
                        break;
                    }
                    CoTaskMemFree(pId);
                }
                pItem->Release();
            }
        }
    }

    return true;
}

bool AudioEngine::SelectDefaultDevice() {
    if (!m_pEnumerator) {
        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&m_pEnumerator));
        if (FAILED(hr) || !m_pEnumerator) return false;
    }

    IMMDevice* pDev = nullptr;
    HRESULT hr = m_pEnumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &pDev);
    if (FAILED(hr) || !pDev) return false;

    bool ok = ActivateDevice(pDev);
    if (ok) {
        m_bUseDefaultDevice = true;
    }
    pDev->Release();
    return ok;
}

bool AudioEngine::SelectDeviceByIndex(UINT index) {
    if (!m_pDeviceCollection) return false;
    UINT count = GetDeviceCount();
    if (count == 0 || index >= count) return false;

    IMMDevice* pDev = nullptr;
    if (FAILED(m_pDeviceCollection->Item(index, &pDev)) || !pDev) return false;
    bool ok = ActivateDevice(pDev);
    if (ok) {
        m_selectedDeviceIdx = static_cast<int32_t>(index);
    }
    pDev->Release();
    return ok;
}

bool AudioEngine::SelectDeviceById(const std::wstring& deviceId) {
    if (!m_pDeviceCollection || deviceId.empty()) return false;
    UINT count = GetDeviceCount();
    for (UINT i = 0; i < count; ++i) {
        IMMDevice* pDev = nullptr;
        if (SUCCEEDED(m_pDeviceCollection->Item(i, &pDev)) && pDev) {
            LPWSTR pId = nullptr;
            bool matched = false;
            if (SUCCEEDED(pDev->GetId(&pId)) && pId) {
                if (lstrcmpW(deviceId.c_str(), pId) == 0) {
                    if (ActivateDevice(pDev)) {
                        m_selectedDeviceIdx = static_cast<int32_t>(i);
                        m_bUseDefaultDevice = false;
                        matched = true;
                    }
                }
                CoTaskMemFree(pId);
            }
            pDev->Release();
            if (matched) return true;
        }
    }
    return false;
}

std::wstring AudioEngine::GetCurrentDeviceId() const {
    return m_pwszDeviceId ? std::wstring(m_pwszDeviceId) : std::wstring();
}

UINT AudioEngine::GetChannelCount() const {
    if (!m_pDevice || !m_pMeterInfo) return 0;
    UINT chCount = 0;
    if (FAILED(m_pMeterInfo->GetMeteringChannelCount(&chCount))) return 0;
    return chCount;
}

void AudioEngine::RecountEnabledChannels() {
    m_enabledChannelCount = 0;
    UINT chCount = GetChannelCount();
    UINT limit = (chCount < MAX_CHANNELS) ? chCount : MAX_CHANNELS;
    for (UINT i = 0; i < limit; ++i) {
        if (m_channelEnabled[i]) {
            m_enabledChannelCount++;
        }
    }
}

bool AudioEngine::IsChannelEnabled(UINT ch) const {
    if (ch >= MAX_CHANNELS) return false;
    return m_channelEnabled[ch];
}

void AudioEngine::SetChannelEnabled(UINT ch, bool enabled) {
    if (ch >= MAX_CHANNELS) return;
    if (m_channelEnabled[ch] != enabled) {
        m_channelEnabled[ch] = enabled;
        RecountEnabledChannels();
    }
}

uint32_t AudioEngine::GetChannelMask() const {
    uint32_t mask = 0;
    for (uint32_t i = 0; i < MAX_CHANNELS; ++i) {
        if (m_channelEnabled[i]) {
            mask |= (1u << i);
        }
    }
    return mask;
}

void AudioEngine::ApplyChannelMask(uint32_t mask) {
    for (uint32_t i = 0; i < MAX_CHANNELS; ++i) {
        m_channelEnabled[i] = ((mask & (1u << i)) != 0);
    }
    RecountEnabledChannels();
}

void AudioEngine::ResetHistory() {
    std::memset(m_masterHistory, 0, sizeof(m_masterHistory));
    std::memset(m_channelHistory, 0, sizeof(m_channelHistory));
    for (uint32_t i = 0; i <= MAX_CHANNELS; ++i) {
        m_sum[i] = 0.0f;
        m_count[i] = 0;
    }
}

bool AudioEngine::SaveCurrentVolumes() {
    if (!m_pDevice || !m_pEndpointVolume) return false;
    UINT chCount = 0;
    if (FAILED(m_pEndpointVolume->GetChannelCount(&chCount)) || chCount == 0) return false;

    ResetHistory();
    m_pEndpointVolume->GetMasterVolumeLevelScalar(&m_savedVol[0]);
    m_prevMasterVol = m_savedVol[0];
    m_lastSetMasterVol = m_savedVol[0];
    UINT limit = (chCount < MAX_CHANNELS) ? chCount : MAX_CHANNELS;
    for (UINT ch = 0; ch < limit; ++ch) {
        m_pEndpointVolume->GetChannelVolumeLevelScalar(ch, &m_savedVol[ch + 1]);
        m_prevChannelVol[ch] = m_savedVol[ch + 1];
        m_lastSetChannelVol[ch] = m_savedVol[ch + 1];
    }
    return true;
}

bool AudioEngine::RestoreSavedVolumes() {
    if (!m_pDevice || !m_pEndpointVolume) return false;
    UINT chCount = 0;
    m_pEndpointVolume->GetChannelCount(&chCount);
    UINT limit = (chCount < MAX_CHANNELS) ? chCount : MAX_CHANNELS;

    float curMaster = -1.0f;
    if (SUCCEEDED(m_pEndpointVolume->GetMasterVolumeLevelScalar(&curMaster))) {
        m_prevMasterVol = curMaster;
    }
    for (UINT ch = 0; ch < limit; ++ch) {
        float cv = -1.0f;
        if (SUCCEEDED(m_pEndpointVolume->GetChannelVolumeLevelScalar(ch, &cv))) {
            m_prevChannelVol[ch] = cv;
        }
    }

    if (m_savedVol[0] != -1.0f) {
        m_lastSetMasterVol = m_savedVol[0];
        m_lastSelfSetWasMaster = true;
        m_lastSelfSetTick = GetTickCount();
        m_pEndpointVolume->SetMasterVolumeLevelScalar(m_savedVol[0], &m_guidEventContext);
        m_savedVol[0] = -1.0f;
    }
    for (UINT ch = 0; ch < limit; ++ch) {
        if (m_savedVol[ch + 1] != -1.0f) {
            m_lastSetChannelVol[ch] = m_savedVol[ch + 1];
            m_lastSelfSetWasMaster = false;
            m_lastSelfSetTick = GetTickCount();
            m_pEndpointVolume->SetChannelVolumeLevelScalar(ch, m_savedVol[ch + 1], &m_guidEventContext);
            m_savedVol[ch + 1] = -1.0f;
        }
    }
    return true;
}

void AudioEngine::ProcessTick() {
    if (!m_bEnabled || !m_pDevice || !m_pEndpointVolume || !m_pMeterInfo || m_bMuted) {
        return;
    }
    if (m_mode == MODE_PER_CHANNEL) {
        FilterPerChannel();
    } else {
        FilterMaster();
    }
}

// Per-channel limiter (matches SoundLock.exe 0x00405c70, plus safe fallback for
// virtual devices like FxSound where EndpointVolume has 1 channel but Meter has 2+)
void AudioEngine::FilterPerChannel() {
    if (!m_pDevice || m_enabledChannelCount == 0) return;

    UINT chCount = 0;
    if (FAILED(m_pMeterInfo->GetMeteringChannelCount(&chCount)) || chCount == 0) return;
    if (chCount > MAX_CHANNELS) chCount = MAX_CHANNELS;

    std::vector<float> peaks(chCount, 0.0f);
    if (FAILED(m_pMeterInfo->GetChannelsPeakValues(chCount, peaks.data()))) return;

    UINT epChCount = 0;
    if (FAILED(m_pEndpointVolume->GetChannelCount(&epChCount)) || epChCount == 0) return;

    // If the audio endpoint only exposes fewer volume channels than metering channels
    // (e.g. FxSound Speakers: EndpointCh=1, MeterCh=2), limit via master volume using
    // the max peak of all enabled channels so no channel is missed.
    if (epChCount < chCount) {
        float maxPeak = 0.0f;
        for (UINT ch = 0; ch < chCount; ++ch) {
            if (m_channelEnabled[ch] && peaks[ch] > maxPeak) {
                maxPeak = peaks[ch];
            }
        }
        ApplyMasterLimiterFromPeak(maxPeak);
        return;
    }

    // Snapshot all current endpoint channel volumes before modifying any channel
    // so intermediate hardware/driver callbacks during per-channel updates are never misclassified.
    UINT epLimit = (epChCount < MAX_CHANNELS) ? epChCount : MAX_CHANNELS;
    float curChVols[MAX_CHANNELS] = {};
    bool  hasCurCh[MAX_CHANNELS]  = {};
    for (UINT ch = 0; ch < epLimit; ++ch) {
        if (SUCCEEDED(m_pEndpointVolume->GetChannelVolumeLevelScalar(ch, &curChVols[ch]))) {
            hasCurCh[ch] = true;
            m_prevChannelVol[ch] = curChVols[ch];
            if (m_lastSetChannelVol[ch] < 0.0f) {
                m_lastSetChannelVol[ch] = curChVols[ch];
            }
        }
    }

    for (UINT ch = 0; ch < chCount; ++ch) {
        if (!m_channelEnabled[ch]) continue;
        if (!hasCurCh[ch]) continue;

        float curVol = curChVols[ch];

        float savedVol = m_savedVol[ch + 1];
        if (savedVol < 0.0f) continue;

        float peak = peaks[ch];
        if (peak < 0.0f) {
            if (savedVol == curVol) continue;
        }
        if (peak < 1e-5f) {
            peak = 0.0f;
        } else if (peak > 0.999f) {
            peak = 1.0f;
        }

        float loudness = savedVol * peak * 100.0f;
        float avg = 0.0f;
        uint32_t& cnt = m_count[ch + 1];
        float& sum = m_sum[ch + 1];

        if (cnt + 1 < HISTORY_LEN) {
            m_channelHistory[ch][cnt] = loudness;
            sum += loudness;
            cnt++;
            if (sum > 0.0f) {
                avg = sum / static_cast<float>(cnt);
            }
        } else {
            sum = (sum + loudness) - m_channelHistory[ch][0];
            std::memmove(&m_channelHistory[ch][0], &m_channelHistory[ch][1], (HISTORY_LEN - 1) * sizeof(float));
            m_channelHistory[ch][HISTORY_LEN - 1] = loudness;
            if (sum > 0.0f) {
                avg = static_cast<float>(sum / static_cast<double>(HISTORY_LEN));
            } else {
                avg = 0.0f;
            }
        }

        float targetVol = 0.0f;
        if (m_soundLevel == 0) {
            targetVol = 0.0f;
        } else {
            float limit = static_cast<float>(m_soundLevel);
            if (limit < loudness) {
                float targetPeak = (limit / loudness) * savedVol;
                if (targetPeak <= curVol) {
                    targetVol = targetPeak;
                } else {
                    float targetAvg = (avg > 0.0f) ? ((limit / avg) * savedVol) : savedVol;
                    if (targetAvg > savedVol) targetAvg = savedVol;
                    targetVol = (targetPeak < targetAvg) ? targetPeak : targetAvg;
                }
            } else {
                float targetAvg = (avg > 0.0f) ? ((limit / avg) * savedVol) : savedVol;
                if (targetAvg > savedVol) targetAvg = savedVol;
                targetVol = targetAvg;
            }
        }

        // Smooth ramp-up: max +0.005 per 10ms tick
        if (targetVol > curVol) {
            if (targetVol - curVol > 0.005f) {
                targetVol = curVol + 0.005f;
                if (targetVol > 1.0f) targetVol = 1.0f;
            }
        }

        if (targetVol >= 0.0f && targetVol <= 1.0f && std::fabs(targetVol - curVol) > 1e-4f) {
            m_prevChannelVol[ch] = curVol;
            m_lastSetChannelVol[ch] = targetVol;
            m_lastSelfSetWasMaster = false;
            m_lastSelfSetTick = GetTickCount();
            m_pEndpointVolume->SetChannelVolumeLevelScalar(ch, targetVol, &m_guidEventContext);
        }
    }
}

// Exact replica of SoundLock.exe 0x00406020
void AudioEngine::FilterMaster() {
    if (!m_pDevice) return;

    float peak = 0.0f;
    if (FAILED(m_pMeterInfo->GetPeakValue(&peak))) return;
    if (peak < 0.0f) return;

    ApplyMasterLimiterFromPeak(peak);
}

void AudioEngine::ApplyMasterLimiterFromPeak(float peak) {
    float curVol = 0.0f;
    if (FAILED(m_pEndpointVolume->GetMasterVolumeLevelScalar(&curVol))) return;

    float savedVol = m_savedVol[0];
    if (savedVol < 0.0f) return;

    if (peak < 1e-5f) {
        peak = 0.0f;
    } else if (peak > 0.999f) {
        peak = 1.0f;
    }

    float loudness = savedVol * 100.0f * peak;
    float avg = 0.0f;
    uint32_t& cnt = m_count[0];
    float& sum = m_sum[0];

    if (cnt + 1 < HISTORY_LEN) {
        m_masterHistory[cnt] = loudness;
        sum += loudness;
        cnt++;
        if (sum > 0.0f) {
            avg = sum / static_cast<float>(cnt);
        }
    } else {
        sum = (sum + loudness) - m_masterHistory[0];
        std::memmove(&m_masterHistory[0], &m_masterHistory[1], (HISTORY_LEN - 1) * sizeof(float));
        m_masterHistory[HISTORY_LEN - 1] = loudness;
        if (sum > 0.0f) {
            avg = static_cast<float>(sum / static_cast<double>(HISTORY_LEN));
        } else {
            avg = 0.0f;
        }
    }

    float targetVol = 0.0f;
    if (m_soundLevel == 0) {
        targetVol = 0.0f;
    } else {
        float limit = static_cast<float>(m_soundLevel);
        if (limit < loudness) {
            float targetPeak = (limit / loudness) * savedVol;
            if (targetPeak <= curVol) {
                targetVol = targetPeak;
            } else {
                float targetAvg = (avg > 0.0f) ? ((limit / avg) * savedVol) : savedVol;
                if (targetAvg > savedVol) targetAvg = savedVol;
                targetVol = (targetPeak < targetAvg) ? targetPeak : targetAvg;
            }
        } else {
            float targetAvg = (avg > 0.0f) ? ((limit / avg) * savedVol) : savedVol;
            if (targetAvg > savedVol) targetAvg = savedVol;
            targetVol = targetAvg;
        }
    }

    if (targetVol > curVol) {
        if (targetVol - curVol > 0.005f) {
            targetVol = curVol + 0.005f;
            if (targetVol > 1.0f) targetVol = 1.0f;
        }
    }

    if (targetVol >= 0.0f && targetVol <= 1.0f && std::fabs(targetVol - curVol) > 1e-4f) {
        m_prevMasterVol = curVol;
        m_lastSetMasterVol = targetVol;
        m_lastSelfSetWasMaster = true;
        m_lastSelfSetTick = GetTickCount();
        m_pEndpointVolume->SetMasterVolumeLevelScalar(targetVol, &m_guidEventContext);
    }
}

// Display peak values (0..100) with accurate fallback to master volume on 1-channel endpoints
bool AudioEngine::GetDisplayPeakValues(std::vector<float>& outPeaks) const {
    std::vector<float> dummyInput;
    return GetDisplayMeterData(outPeaks, dummyInput);
}

// Dual-layer meter data:
//   outOutputPeaks = post-limited actual output loudness (curVol * peak * 100)
//   outInputPeaks  = pre-limited real-time source loudness (savedVol * peak * 100 when enabled)
bool AudioEngine::GetDisplayMeterData(std::vector<float>& outOutputPeaks, std::vector<float>& outInputPeaks) const {
    outOutputPeaks.clear();
    outInputPeaks.clear();
    if (!m_pDevice || !m_pMeterInfo || !m_pEndpointVolume) return false;

    if (m_mode == MODE_MASTER) {
        float peak = 0.0f;
        float curVol = 0.0f;
        if (FAILED(m_pMeterInfo->GetPeakValue(&peak))) return false;
        if (FAILED(m_pEndpointVolume->GetMasterVolumeLevelScalar(&curVol))) return false;

        float outVal = (curVol == 0.0f) ? 0.0f : (curVol * 100.0f * peak);
        float baseVol = (m_bEnabled && m_savedVol[0] >= 0.0f) ? m_savedVol[0] : curVol;
        float inVal = (baseVol == 0.0f) ? 0.0f : (baseVol * 100.0f * peak);

        outOutputPeaks.push_back(outVal);
        outInputPeaks.push_back(inVal);
        return true;
    } else {
        UINT chCount = 0;
        if (FAILED(m_pMeterInfo->GetMeteringChannelCount(&chCount))) return false;
        if (chCount == 0) return true;
        if (chCount > MAX_CHANNELS) chCount = MAX_CHANNELS;

        std::vector<float> rawPeaks(chCount, 0.0f);
        if (FAILED(m_pMeterInfo->GetChannelsPeakValues(chCount, rawPeaks.data()))) {
            return false;
        }

        float masterVol = 1.0f;
        bool hasMasterVol = SUCCEEDED(m_pEndpointVolume->GetMasterVolumeLevelScalar(&masterVol));
        float savedMaster = (m_bEnabled && m_savedVol[0] >= 0.0f) ? m_savedVol[0] : masterVol;

        outOutputPeaks.resize(chCount, 0.0f);
        outInputPeaks.resize(chCount, 0.0f);

        for (UINT ch = 0; ch < chCount; ++ch) {
            float curVol = 0.0f;
            float baseVol = 0.0f;
            if (SUCCEEDED(m_pEndpointVolume->GetChannelVolumeLevelScalar(ch, &curVol))) {
                baseVol = (m_bEnabled && m_savedVol[ch + 1] >= 0.0f) ? m_savedVol[ch + 1] : curVol;
            } else if (hasMasterVol) {
                curVol = masterVol;
                baseVol = savedMaster;
            } else {
                curVol = 1.0f;
                baseVol = 1.0f;
            }
            outOutputPeaks[ch] = (curVol == 0.0f) ? 0.0f : (curVol * rawPeaks[ch] * 100.0f);
            outInputPeaks[ch]  = (baseVol == 0.0f) ? 0.0f : (baseVol * rawPeaks[ch] * 100.0f);
        }
        return true;
    }
}

// COM Notification Callbacks -> PostMessage to UI thread
void AudioEngine::OnDeviceAdded(LPCWSTR /*pwstrDeviceId*/) {
    if (m_hwndNotify) {
        PostMessageW(m_hwndNotify, WM_APP_DEVICE_ADDED, 0, 0);
    }
}

void AudioEngine::OnDeviceRemoved(LPCWSTR pwstrDeviceId) {
    WPARAM isCurrent = 0;
    if (m_pwszDeviceId && pwstrDeviceId && wcscmp(pwstrDeviceId, m_pwszDeviceId) == 0) {
        isCurrent = 1;
    }
    if (m_hwndNotify) {
        PostMessageW(m_hwndNotify, WM_APP_DEVICE_REMOVED, isCurrent, 0);
    }
}

void AudioEngine::OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState) {
    WPARAM isCurrentDisabled = 0;
    if (m_pwszDeviceId && pwstrDeviceId &&
        wcscmp(pwstrDeviceId, m_pwszDeviceId) == 0 &&
        dwNewState == DEVICE_STATE_DISABLED) {
        isCurrentDisabled = 1;
    }
    if (m_hwndNotify) {
        PostMessageW(m_hwndNotify, WM_APP_DEVICE_STATE, isCurrentDisabled, 0);
    }
}

void AudioEngine::OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR pwstrDefaultDeviceId) {
    if (flow != eRender || role != eMultimedia || !pwstrDefaultDeviceId) return;
    if (m_pwszDeviceId && wcscmp(pwstrDefaultDeviceId, m_pwszDeviceId) == 0) return;
    if (m_bUseDefaultDevice && m_hwndNotify) {
        PostMessageW(m_hwndNotify, WM_APP_DEFAULT_CHANGED, 0, 0);
    }
}

void AudioEngine::OnPropertyValueChanged(LPCWSTR pwstrDeviceId, const PROPERTYKEY key) {
    if (!m_pwszDeviceId || !pwstrDeviceId) return;
    if (wcscmp(pwstrDeviceId, m_pwszDeviceId) != 0) return;
    if (key.pid == 6 && m_hwndNotify) { // Device format / channel layout changed
        PostMessageW(m_hwndNotify, WM_APP_PROP_CHANGED, 0, 0);
    }
}

void AudioEngine::OnEndpointVolumeNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) {
    m_bMuted = pNotify->bMuted;
    if (!m_pDevice) return;
    if (IsEqualGUID(m_guidEventContext, GUID_NULL)) return;
    if (IsEqualGUID(pNotify->guidEventContext, m_guidEventContext)) return;

    // Ignore volume-sync echoes from virtual audio drivers (e.g. FxSound) or
    // USB DAC hardware quantization (e.g. 2- X1) that re-broadcast our own
    // volume adjustment under a different GUID.
    if (m_lastSelfSetTick != 0 && (GetTickCount() - m_lastSelfSetTick) < 400) {
        constexpr float kEchoTol = 0.012f; // 1.2% tolerance covers hardware dB steps, catches >=2% user steps

        if (m_lastSelfSetWasMaster) {
            if (m_lastSetMasterVol >= 0.0f &&
                (std::fabs(pNotify->fMasterVolume - m_lastSetMasterVol) < kEchoTol ||
                 (m_prevMasterVol >= 0.0f && std::fabs(pNotify->fMasterVolume - m_prevMasterVol) < kEchoTol))) {
                m_prevMasterVol = pNotify->fMasterVolume;
                return;
            }
        } else if (pNotify->nChannels > 0) {
            bool allChannelsMatch = true;
            UINT limit = (pNotify->nChannels < MAX_CHANNELS) ? pNotify->nChannels : MAX_CHANNELS;
            for (UINT ch = 0; ch < limit; ++ch) {
                float v = pNotify->afChannelVolumes[ch];
                bool matchSet  = (m_lastSetChannelVol[ch] >= 0.0f && std::fabs(v - m_lastSetChannelVol[ch]) < kEchoTol);
                bool matchPrev = (m_prevChannelVol[ch] >= 0.0f    && std::fabs(v - m_prevChannelVol[ch]) < kEchoTol);
                if (!matchSet && !matchPrev) {
                    allChannelsMatch = false;
                    break;
                }
            }
            if (allChannelsMatch) {
                for (UINT ch = 0; ch < limit; ++ch) {
                    m_prevChannelVol[ch] = pNotify->afChannelVolumes[ch];
                }
                return;
            }
        }
    }

    // External volume change (e.g., user moved Windows volume slider)
    if (m_hwndNotify) {
        PostMessageW(m_hwndNotify, WM_APP_EXT_VOL_CHANGED, 0, 0);
    }
}
