#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <string>
#include <vector>
#include <cstdint>

#ifndef __IAudioMeterInformation_INTERFACE_DEFINED__
#define __IAudioMeterInformation_INTERFACE_DEFINED__
MIDL_INTERFACE("C02216F6-8C67-4B5B-9D00-D008E73E0064")
IAudioMeterInformation : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannelCount) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};
#ifdef __CRT_UUID_DECL
__CRT_UUID_DECL(IAudioMeterInformation, 0xC02216F6, 0x8C67, 0x4B5B, 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64)
#endif
#endif

constexpr uint32_t MAX_CHANNELS = 14;
constexpr uint32_t HISTORY_LEN  = 300; // 300 * 10ms = 3.0 seconds

enum FilterMode : uint32_t {
    MODE_PER_CHANNEL = 0,
    MODE_MASTER      = 1
};

class AudioEngine {
public:
    explicit AudioEngine(HWND hwndNotify);
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // Device enumeration & selection
    bool RefreshDeviceList();
    UINT GetDeviceCount() const;
    bool GetDeviceFriendlyName(UINT index, std::wstring& outName) const;
    bool SelectDefaultDevice();
    bool SelectDeviceByIndex(UINT index);
    bool SelectDeviceById(const std::wstring& deviceId);
    void ReleaseActiveDevice();

    // State & control
    bool SaveCurrentVolumes();
    bool RestoreSavedVolumes();
    void ProcessTick(); // Called every 10ms by timer
    bool GetDisplayPeakValues(std::vector<float>& outPeaks) const;
    bool GetDisplayMeterData(std::vector<float>& outOutputPeaks, std::vector<float>& outInputPeaks) const;

    // Channel helpers
    UINT GetChannelCount() const;
    void RecountEnabledChannels();
    bool IsChannelEnabled(UINT ch) const;
    void SetChannelEnabled(UINT ch, bool enabled);
    uint32_t GetChannelMask() const;
    void ApplyChannelMask(uint32_t mask);

    // Getters / Setters
    bool IsEnabled() const { return m_bEnabled; }
    void SetEnabled(bool enabled) { m_bEnabled = enabled; }

    bool IsMuted() const { return m_bMuted != FALSE; }
    bool HasActiveDevice() const { return m_pDevice != nullptr && m_pEndpointVolume != nullptr && m_pMeterInfo != nullptr; }

    FilterMode GetMode() const { return m_mode; }
    void SetMode(FilterMode mode) { m_mode = mode; }

    uint32_t GetSoundLevel() const { return m_soundLevel; }
    void SetSoundLevel(uint32_t level) { m_soundLevel = (level <= 100) ? level : 100; }

    bool UseDefaultDevice() const { return m_bUseDefaultDevice; }
    void SetUseDefaultDevice(bool useDefault) { m_bUseDefaultDevice = useDefault; }

    int32_t GetSelectedDeviceIndex() const { return m_selectedDeviceIdx; }
    std::wstring GetCurrentDeviceId() const;
    uint32_t GetEnabledChannelCount() const { return m_enabledChannelCount; }

    // Internal callbacks invoked by COM sinks
    void OnDeviceAdded(LPCWSTR pwstrDeviceId);
    void OnDeviceRemoved(LPCWSTR pwstrDeviceId);
    void OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState);
    void OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR pwstrDefaultDeviceId);
    void OnPropertyValueChanged(LPCWSTR pwstrDeviceId, const PROPERTYKEY key);
    void OnEndpointVolumeNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify);

private:
    bool ActivateDevice(IMMDevice* pDevice);
    void ResetHistory();
    void FilterPerChannel();
    void FilterMaster();
    void ApplyMasterLimiterFromPeak(float peak);
    static bool ReadDeviceFriendlyName(IMMDevice* pDevice, std::wstring& outName);

    class NotificationSink;
    class VolumeCallbackSink;

    HWND m_hwndNotify = nullptr;
    GUID m_guidEventContext = GUID_NULL;

    IMMDeviceEnumerator*    m_pEnumerator       = nullptr;
    IMMDeviceCollection*    m_pDeviceCollection = nullptr;
    IMMDevice*              m_pDevice           = nullptr;
    IAudioEndpointVolume*   m_pEndpointVolume   = nullptr;
    IAudioMeterInformation* m_pMeterInfo        = nullptr;
    LPWSTR                  m_pwszDeviceId      = nullptr;

    NotificationSink*       m_pNotifySink       = nullptr;
    VolumeCallbackSink*     m_pVolumeSink       = nullptr;

    BOOL       m_bMuted              = TRUE;
    bool       m_bEnabled            = false;
    bool       m_bUseDefaultDevice   = true;
    FilterMode m_mode                = MODE_PER_CHANNEL;
    uint32_t   m_soundLevel          = 100;
    int32_t    m_selectedDeviceIdx   = -1;
    uint32_t   m_enabledChannelCount = 0;

    // Index 0 = master, indices 1..14 = channels 0..13
    float      m_savedVol[MAX_CHANNELS + 1];
    bool       m_channelEnabled[MAX_CHANNELS + 1];

    // Self-set volume echo filter (prevents virtual drivers like FxSound or USB DAC
    // hardware dB quantization from echoing our own volume change with a different GUID)
    float      m_prevMasterVol        = -1.0f;
    float      m_lastSetMasterVol     = -1.0f;
    float      m_prevChannelVol[MAX_CHANNELS];
    float      m_lastSetChannelVol[MAX_CHANNELS];
    bool       m_lastSelfSetWasMaster = false;
    DWORD      m_lastSelfSetTick      = 0;

    // 300-sample moving average buffers (matching original 0x12c samples)
    float      m_masterHistory[HISTORY_LEN];
    float      m_channelHistory[MAX_CHANNELS][HISTORY_LEN];
    float      m_sum[MAX_CHANNELS + 1];
    uint32_t   m_count[MAX_CHANNELS + 1];
};
