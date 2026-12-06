#include "monitor/wmi_backend.h"

#include <oleauto.h>
#include <wbemidl.h>

namespace bm {

WmiBrightnessBackend::~WmiBrightnessBackend() {
    Release();
    UninitializeThread();
}

void WmiBrightnessBackend::Release() noexcept {
    if (services_) {
        services_->Release();
        services_ = nullptr;
    }
    if (locator_) {
        locator_->Release();
        locator_ = nullptr;
    }
}

void WmiBrightnessBackend::UninitializeThread() noexcept {
    Release();
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

bool WmiBrightnessBackend::EnsureConnected() {
    if (services_) return true;

    if (!comInitialized_) {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            comInitialized_ = true;
        } else if (hr != RPC_E_CHANGED_MODE) {
            return false;
        }
        // Best-effort COM security init (RPC_E_TOO_LATE is benign)
        CoInitializeSecurity(
            nullptr, -1, nullptr, nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr, EOAC_NONE, nullptr);
    }

    if (!locator_) {
        const HRESULT hr = CoCreateInstance(
            CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
            IID_IWbemLocator, reinterpret_cast<void**>(&locator_));
        if (FAILED(hr) || !locator_) {
            locator_ = nullptr;
            return false;
        }
    }

    BSTR ns = SysAllocString(L"ROOT\\WMI");
    if (!ns) return false;

    const HRESULT hr = locator_->ConnectServer(
        ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services_);
    SysFreeString(ns);

    if (FAILED(hr) || !services_) {
        services_ = nullptr;
        return false;
    }

    CoSetProxyBlanket(
        services_,
        RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr, EOAC_NONE);

    return true;
}

bool WmiBrightnessBackend::QueryDisplays(std::vector<WmiDisplayBrightness>& outDisplays) {
    outDisplays.clear();
    if (!EnsureConnected()) return false;

    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT InstanceName, CurrentBrightness, Level FROM WmiMonitorBrightness WHERE Active = TRUE");
    if (!lang || !query) {
        if (lang) SysFreeString(lang);
        if (query) SysFreeString(query);
        return false;
    }

    IEnumWbemClassObject* enumerator = nullptr;
    HRESULT hr = services_->ExecQuery(
        lang, query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr, &enumerator);
    SysFreeString(lang);
    SysFreeString(query);

    if (FAILED(hr) || !enumerator) {
        return false;
    }

    while (true) {
        IWbemClassObject* obj = nullptr;
        ULONG returned = 0;
        hr = enumerator->Next(2000, 1, &obj, &returned);
        if (FAILED(hr) || returned == 0 || !obj) {
            break;
        }

        WmiDisplayBrightness item;
        VARIANT vtName{};
        VariantInit(&vtName);
        if (SUCCEEDED(obj->Get(L"InstanceName", 0, &vtName, nullptr, nullptr)) && vtName.vt == VT_BSTR && vtName.bstrVal) {
            item.instanceName = vtName.bstrVal;
        }
        VariantClear(&vtName);

        VARIANT vtCur{};
        VariantInit(&vtCur);
        if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &vtCur, nullptr, nullptr))) {
            if (vtCur.vt == VT_UI1) item.currentBrightness = vtCur.bVal;
            else if (vtCur.vt == VT_I4) item.currentBrightness = vtCur.lVal;
            else if (vtCur.vt == VT_UI4) item.currentBrightness = static_cast<int>(vtCur.ulVal);
        }
        VariantClear(&vtCur);

        VARIANT vtLevels{};
        VariantInit(&vtLevels);
        if (SUCCEEDED(obj->Get(L"Level", 0, &vtLevels, nullptr, nullptr)) &&
            (vtLevels.vt == (VT_ARRAY | VT_UI1)) && vtLevels.parray) {
            LONG lBound = 0, uBound = -1;
            if (SUCCEEDED(SafeArrayGetLBound(vtLevels.parray, 1, &lBound)) &&
                SUCCEEDED(SafeArrayGetUBound(vtLevels.parray, 1, &uBound)) && uBound >= lBound) {
                const uint8_t* rawData = nullptr;
                if (SUCCEEDED(SafeArrayAccessData(vtLevels.parray, reinterpret_cast<void**>(const_cast<uint8_t**>(&rawData)))) && rawData) {
                    const size_t count = static_cast<size_t>(uBound - lBound + 1);
                    item.levels.assign(rawData, rawData + count);
                    SafeArrayUnaccessData(vtLevels.parray);
                }
            }
        }
        VariantClear(&vtLevels);

        obj->Release();
        if (!item.instanceName.empty()) {
            outDisplays.push_back(std::move(item));
        }
    }

    enumerator->Release();
    return !outDisplays.empty();
}

bool WmiBrightnessBackend::SetBrightness(const std::wstring& instanceName, uint8_t level) {
    if (!EnsureConnected()) return false;

    BSTR className = SysAllocString(L"WmiMonitorBrightnessMethods");
    if (!className) return false;

    IWbemClassObject* classObj = nullptr;
    HRESULT hr = services_->GetObject(className, 0, nullptr, &classObj, nullptr);
    SysFreeString(className);
    if (FAILED(hr) || !classObj) {
        return false;
    }

    IWbemClassObject* inParamsDef = nullptr;
    hr = classObj->GetMethod(L"WmiSetBrightness", 0, &inParamsDef, nullptr);
    classObj->Release();
    if (FAILED(hr) || !inParamsDef) {
        return false;
    }

    IWbemClassObject* inParams = nullptr;
    hr = inParamsDef->SpawnInstance(0, &inParams);
    inParamsDef->Release();
    if (FAILED(hr) || !inParams) {
        return false;
    }

    VARIANT vtTimeout{};
    VariantInit(&vtTimeout);
    vtTimeout.vt = VT_I4;
    vtTimeout.lVal = 0;
    inParams->Put(L"Timeout", 0, &vtTimeout, 0);
    VariantClear(&vtTimeout);

    VARIANT vtBrightness{};
    VariantInit(&vtBrightness);
    vtBrightness.vt = VT_UI1;
    vtBrightness.bVal = level;
    inParams->Put(L"Brightness", 0, &vtBrightness, 0);
    VariantClear(&vtBrightness);

    // Escape backslashes in instance name for WMI object path
    std::wstring escaped;
    escaped.reserve(instanceName.size() + 16);
    for (wchar_t c : instanceName) {
        if (c == L'\\' || c == L'"') escaped.push_back(L'\\');
        escaped.push_back(c);
    }
    const std::wstring objPath = L"WmiMonitorBrightnessMethods.InstanceName=\"" + escaped + L"\"";
    BSTR bstrPath = SysAllocString(objPath.c_str());
    BSTR bstrMethod = SysAllocString(L"WmiSetBrightness");

    bool ok = false;
    if (bstrPath && bstrMethod) {
        IWbemClassObject* outParams = nullptr;
        hr = services_->ExecMethod(bstrPath, bstrMethod, 0, nullptr, inParams, &outParams, nullptr);
        if (outParams) outParams->Release();
        ok = SUCCEEDED(hr);
    }

    if (bstrPath) SysFreeString(bstrPath);
    if (bstrMethod) SysFreeString(bstrMethod);
    inParams->Release();
    return ok;
}

} // namespace bm
