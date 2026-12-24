// Сколько раз Windows сменила вывод звука по умолчанию (наушники подключили, отключили, выбрали другие).
// Сам обработчик только считает. Останавливать или открывать в нём устройство нельзя: Windows держит при вызове
// свою блокировку, и закрытие устройства из окна в этот же миг зависает навсегда (так висла 1.0.4 — это делала miniaudio).
#pragma once
#include <windows.h>
#include <mmdeviceapi.h>

#include <atomic>

class OutputWatch : public IMMNotificationClient {
public:
    // Звать из потока, где уже был CoInitialize(Ex). Живёт до конца программы.
    static unsigned Changes() {
        static OutputWatch* w = new OutputWatch;
        return w->changes_.load();
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) ++changes_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }  // объект не удаляется
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

private:
    OutputWatch() {
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices_))))
            devices_->RegisterEndpointNotificationCallback(this);
    }
    IMMDeviceEnumerator* devices_ = nullptr;
    std::atomic<unsigned> changes_{0};
};
