#include "perf.h"

#include "papel_animado.h"
#include "shell.h"

#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")

namespace {

constexpr uint64_t kSamplesPerMetric = 1024;
constexpr unsigned kSurfaceSlots = 32;
constexpr DWORD kReportIntervalMs = 5000;

struct Sample {
    std::atomic<uint64_t> sequence{ 0 };
    std::atomic<uint64_t> microseconds{ 0 };
};

struct MetricSamples {
    std::atomic<uint64_t> next{ 0 };
    Sample samples[kSamplesPerMetric];
};

struct SurfaceSamples {
    bool used = false;
    wchar_t className[64]{};
    MetricSamples d2d;
    MetricSamples gpu;
};

MetricSamples g_metrics[perf::MetricCount];
MetricSamples g_surfacePaint;
SurfaceSamples g_surfaces[kSurfaceSlots];
std::mutex g_surfaceMutex;
std::atomic<bool> g_enabled{ false };
std::atomic<bool> g_nativeWallpaper{ false };
std::atomic<bool> g_decoderRunning{ false };
std::atomic<bool> g_externalWallpaper{ false };
std::atomic<bool> g_glassActive{ false };
std::atomic<unsigned> g_glassCaptures{ 0 };
std::atomic<unsigned> g_glassSurfaces{ 0 };
std::atomic<uint64_t> g_decoded{ 0 }, g_published{ 0 }, g_delivered{ 0 }, g_presented{ 0 };
std::atomic<uint64_t> g_dropped[perf::DropReasonCount]{};
std::atomic<uint64_t> g_glassFrames{ 0 };
std::atomic<unsigned> g_sourceNum{ 0 }, g_sourceDen{ 0 };
std::atomic<int> g_videoW{ 0 }, g_videoH{ 0 };
std::atomic<double> g_outputFps{ 0 };
std::atomic<uint64_t> g_lastPresentedQpc{ 0 };
std::atomic<uint64_t> g_lastPresentedId{ 0 };
std::atomic<uint64_t> g_presentIntervalQpc{ 0 };
std::atomic<uint64_t> g_freq{ 0 };
std::atomic<uint64_t> g_startedQpc{ 0 };
std::atomic<unsigned> g_clockCount{ 0 }, g_activeClocks{ 0 };
std::mutex g_adapterMutex;
wchar_t g_adapter[128]{};
HANDLE g_stop = nullptr;
std::thread g_reporter;
DWORD g_uiThread = 0;
uint64_t g_previous[perf::MetricCount]{};
uint64_t g_previousSurface[kSurfaceSlots][2]{};
uint64_t g_previousSurfacePaint = 0;
uint64_t g_previousReportQpc = 0;
uint64_t g_previousDecoded = 0, g_previousPublished = 0, g_previousDelivered = 0, g_previousPresented = 0;
uint64_t g_previousDropped[perf::DropReasonCount]{};
uint64_t g_previousGlassFrames = 0;
uint64_t g_previousUiKernel = 0, g_previousUiUser = 0;
uint64_t g_previousProcKernel = 0, g_previousProcUser = 0;

const wchar_t* const kMetricNames[perf::MetricCount] = {
    L"mf_read_sample",
    L"cpu_frame_copy",
    L"frame_publication",
    L"wm_quadro_delivery",
    L"publication_to_desktop_paint",
    L"presented_frame_interval",
    L"stretch_dibits",
    L"desktop_icon_render",
    L"desktop_paint",
    L"layered_desktop_paint",
    L"ui_surface_paint",
    L"gpu_surface_paint",
    L"glass_capture_to_composition",
    L"glass_composition"
};

uint64_t Frequency() {
    uint64_t f = g_freq.load(std::memory_order_relaxed);
    if (!f) {
        LARGE_INTEGER q{};
        QueryPerformanceFrequency(&q);
        f = q.QuadPart > 0 ? (uint64_t)q.QuadPart : 1;
        g_freq.store(f, std::memory_order_relaxed);
    }
    return f;
}

uint64_t ToMicroseconds(uint64_t ticks) {
    return (uint64_t)((long double)ticks * 1000000.0L / Frequency());
}

void StoreSample(MetricSamples& samples, uint64_t us) {
    const uint64_t seq = samples.next.fetch_add(1, std::memory_order_relaxed);
    Sample& slot = samples.samples[seq % kSamplesPerMetric];
    slot.microseconds.store(us, std::memory_order_relaxed);
    slot.sequence.store(seq + 1, std::memory_order_release);
}

void AppendQuoted(std::wstring& dst, const wchar_t* text) {
    dst.push_back(L'"');
    if (text) {
        for (const wchar_t* p = text; *p; ++p) {
            switch (*p) {
            case L'"': dst += L"\\\""; break;
            case L'\\': dst += L"\\\\"; break;
            case L'\n': dst += L"\\n"; break;
            case L'\r': dst += L"\\r"; break;
            case L'\t': dst += L"\\t"; break;
            default:
                if (*p >= 0x20) dst.push_back(*p);
                break;
            }
        }
    }
    dst.push_back(L'"');
}

void AppendUnsigned(std::wstring& dst, uint64_t value) {
    wchar_t b[32]{};
    swprintf_s(b, L"%llu", (unsigned long long)value);
    dst += b;
}

void AppendNumber(std::wstring& dst, double value, int decimals = 2) {
    wchar_t b[64]{};
    swprintf_s(b, L"%.*f", decimals, value);
    dst += b;
}

void AppendTimestamp(std::wstring& dst) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t b[48]{};
    swprintf_s(b, L"%04u-%02u-%02uT%02u:%02u:%02u.%03u",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    AppendQuoted(dst, b);
}

void AppendMetric(std::wstring& dst, const wchar_t* name, MetricSamples& samples, uint64_t& previous) {
    const uint64_t end = samples.next.load(std::memory_order_acquire);
    const uint64_t begin = previous;
    previous = end;
    dst += L"{\"name\":";
    AppendQuoted(dst, name);
    dst += L",\"count\":";
    AppendUnsigned(dst, end - begin);
    if (end == begin) {
        dst += L",\"status\":\"no_samples\"}";
        return;
    }
    if (end - begin > kSamplesPerMetric) {
        dst += L",\"status\":\"sample_capacity_exceeded\"}";
        return;
    }

    std::array<uint64_t, kSamplesPerMetric> values{};
    const size_t count = (size_t)(end - begin);
    bool complete = true;
    for (size_t i = 0; i < count; ++i) {
        const uint64_t seq = begin + i;
        const Sample& sample = samples.samples[seq % kSamplesPerMetric];
        if (sample.sequence.load(std::memory_order_acquire) != seq + 1) {
            complete = false;
            break;
        }
        values[i] = sample.microseconds.load(std::memory_order_relaxed);
    }
    if (!complete) {
        dst += L",\"status\":\"concurrent_sample_overwrite\"}";
        return;
    }

    uint64_t latest = samples.next.load(std::memory_order_acquire);
    if (latest - begin > kSamplesPerMetric) {
        dst += L",\"status\":\"sample_capacity_exceeded\"}";
        return;
    }
    long double sum = 0;
    uint64_t maximum = 0;
    for (size_t i = 0; i < count; ++i) {
        sum += values[i];
        maximum = (std::max)(maximum, values[i]);
    }
    std::sort(values.begin(), values.begin() + count);
    const auto percentile = [&](double p) {
        size_t index = (size_t)std::ceil(p * count);
        if (!index) index = 1;
        return values[(std::min)(index - 1, count - 1)];
    };
    dst += L",\"status\":\"measured\",\"mean_us\":";
    AppendNumber(dst, (double)(sum / count), 2);
    dst += L",\"p50_us\":";
    AppendUnsigned(dst, percentile(0.50));
    dst += L",\"p95_us\":";
    AppendUnsigned(dst, percentile(0.95));
    dst += L",\"p99_us\":";
    AppendUnsigned(dst, percentile(0.99));
    dst += L",\"max_us\":";
    AppendUnsigned(dst, maximum);
    dst.push_back(L'}');
}

void AppendOptionalNumber(std::wstring& dst, bool valid, double value, const wchar_t* reason) {
    if (valid) AppendNumber(dst, value, 2);
    else dst += L"null";
    dst += L",\"reason\":";
    AppendQuoted(dst, valid ? L"measured" : reason);
}

struct GpuCounters {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engine = nullptr;
    PDH_HCOUNTER dedicated = nullptr;
    PDH_HCOUNTER shared = nullptr;
    PDH_STATUS queryStatus = PDH_NO_DATA;
    PDH_STATUS engineStatus = PDH_NO_DATA;
    PDH_STATUS dedicatedStatus = PDH_NO_DATA;
    PDH_STATUS sharedStatus = PDH_NO_DATA;
};

struct GpuSnapshot {
    bool queryValid = false;
    bool has3d = false, hasDecode = false, hasDedicated = false, hasShared = false;
    double threeD = 0, decode = 0;
    uint64_t dedicated = 0, shared = 0;
    const wchar_t* queryReason = L"PDH query unavailable";
    const wchar_t* engineReason = L"GPU Engine counter unavailable";
    const wchar_t* dedicatedReason = L"GPU Process Memory Dedicated Usage unavailable";
    const wchar_t* sharedReason = L"GPU Process Memory Shared Usage unavailable";
};

void InitGpu(GpuCounters& c) {
    c.queryStatus = PdhOpenQueryW(nullptr, 0, &c.query);
    if (c.queryStatus != ERROR_SUCCESS) return;
    c.engineStatus = PdhAddEnglishCounterW(c.query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &c.engine);
    c.dedicatedStatus = PdhAddEnglishCounterW(c.query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &c.dedicated);
    c.sharedStatus = PdhAddEnglishCounterW(c.query, L"\\GPU Process Memory(*)\\Shared Usage", 0, &c.shared);
}

template<typename T>
std::vector<BYTE> FormattedArray(PDH_HCOUNTER c, DWORD format, DWORD& count, PDH_STATUS& status) {
    (void)sizeof(T);
    DWORD bytes = 0;
    count = 0;
    status = c ? PdhGetFormattedCounterArrayW(c, format, &bytes, &count, nullptr) : PDH_INVALID_HANDLE;
    if (status != (PDH_STATUS)PDH_MORE_DATA || !bytes) return {};
    std::vector<BYTE> data(bytes);
    status = PdhGetFormattedCounterArrayW(c, format, &bytes, &count,
        reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(data.data()));
    if (status != ERROR_SUCCESS) {
        count = 0;
        data.clear();
    }
    return data;
}

template<typename T>
std::vector<BYTE> RawArray(PDH_HCOUNTER c, DWORD& count, PDH_STATUS& status) {
    (void)sizeof(T);
    DWORD bytes = 0;
    count = 0;
    status = c ? PdhGetRawCounterArrayW(c, &bytes, &count, nullptr) : PDH_INVALID_HANDLE;
    if (status != (PDH_STATUS)PDH_MORE_DATA || !bytes) return {};
    std::vector<BYTE> data(bytes);
    status = PdhGetRawCounterArrayW(c, &bytes, &count,
        reinterpret_cast<PDH_RAW_COUNTER_ITEM_W*>(data.data()));
    if (status != ERROR_SUCCESS) {
        count = 0;
        data.clear();
    }
    return data;
}

DWORD InstancePid(const wchar_t* name) {
    if (!name) return 0;
    const wchar_t* p = wcsstr(name, L"pid_");
    return p ? wcstoul(p + 4, nullptr, 10) : 0;
}

GpuSnapshot ReadGpu(GpuCounters& c) {
    GpuSnapshot out;
    if (c.queryStatus != ERROR_SUCCESS || !c.query) {
        out.queryReason = L"PdhOpenQueryW failed";
        return out;
    }
    PDH_STATUS collect = PdhCollectQueryData(c.query);
    if (collect != ERROR_SUCCESS) {
        out.queryReason = L"PdhCollectQueryData failed";
        return out;
    }
    out.queryValid = true;
    out.queryReason = L"measured";
    const DWORD pid = GetCurrentProcessId();
    DWORD count = 0;
    auto engine = FormattedArray<PDH_FMT_COUNTERVALUE_ITEM_W>(c.engine,
        PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, count, c.engineStatus);
    if (c.engineStatus == ERROR_SUCCESS) {
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(engine.data());
        for (DWORD i = 0; i < count; ++i) {
            if (InstancePid(items[i].szName) != pid) continue;
            if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA &&
                items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
            const wchar_t* type = wcsstr(items[i].szName, L"engtype_");
            if (!type) continue;
            type += 8;
            if (!_wcsnicmp(type, L"3D", 2) && (type[2] == 0 || type[2] == L'_')) {
                out.has3d = true;
                out.threeD = (std::max)(out.threeD, items[i].FmtValue.doubleValue);
            } else if (!_wcsnicmp(type, L"VideoDecode", 11)) {
                out.hasDecode = true;
                out.decode = (std::max)(out.decode, items[i].FmtValue.doubleValue);
            }
        }
        out.engineReason = L"no matching WacOS process engine instance";
    } else {
        out.engineReason = L"GPU Engine counter returned no valid data";
    }

    auto dedicated = RawArray<PDH_RAW_COUNTER_ITEM_W>(c.dedicated, count, c.dedicatedStatus);
    if (c.dedicatedStatus == ERROR_SUCCESS) {
        auto* items = reinterpret_cast<PDH_RAW_COUNTER_ITEM_W*>(dedicated.data());
        for (DWORD i = 0; i < count; ++i) {
            if (InstancePid(items[i].szName) != pid) continue;
            out.hasDedicated = true;
            out.dedicated += items[i].RawValue.FirstValue;
        }
        out.dedicatedReason = L"no matching WacOS process memory instance";
    } else {
        out.dedicatedReason = L"GPU dedicated-memory counter returned no data";
    }

    auto shared = RawArray<PDH_RAW_COUNTER_ITEM_W>(c.shared, count, c.sharedStatus);
    if (c.sharedStatus == ERROR_SUCCESS) {
        auto* items = reinterpret_cast<PDH_RAW_COUNTER_ITEM_W*>(shared.data());
        for (DWORD i = 0; i < count; ++i) {
            if (InstancePid(items[i].szName) != pid) continue;
            out.hasShared = true;
            out.shared += items[i].RawValue.FirstValue;
        }
        out.sharedReason = L"no matching WacOS process memory instance";
    } else {
        out.sharedReason = L"GPU shared-memory counter returned no data";
    }
    return out;
}

uint64_t FileTimeValue(const FILETIME& ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

bool ProcessTimes(uint64_t& kernel, uint64_t& user) {
    FILETIME create{}, exit{}, k{}, u{};
    if (!GetProcessTimes(GetCurrentProcess(), &create, &exit, &k, &u)) return false;
    kernel = FileTimeValue(k);
    user = FileTimeValue(u);
    return true;
}

bool ThreadTimes(HANDLE thread, uint64_t& kernel, uint64_t& user) {
    FILETIME create{}, exit{}, k{}, u{};
    if (!thread || !GetThreadTimes(thread, &create, &exit, &k, &u)) return false;
    kernel = FileTimeValue(k);
    user = FileTimeValue(u);
    return true;
}

void ReadBuildInfo(wchar_t* version, size_t versionCount, wchar_t* commit, size_t commitCount,
                   wchar_t* fileTime, size_t fileTimeCount) {
    version[0] = commit[0] = fileTime[0] = 0;
    wchar_t path[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, path, MAX_PATH)) {
        HANDLE file = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            FILETIME write{};
            if (GetFileTime(file, nullptr, nullptr, &write)) {
                SYSTEMTIME st{};
                if (FileTimeToSystemTime(&write, &st))
                    swprintf_s(fileTime, fileTimeCount, L"%04u-%02u-%02uT%02u:%02u:%02uZ",
                        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            }
            CloseHandle(file);
        }
    }

    wchar_t versionPath[MAX_PATH]{};
    swprintf_s(versionPath, L"%ls\\versao.txt", shell::dir.c_str());
    HANDLE file = CreateFileW(versionPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    char bytes[512]{};
    DWORD read = 0;
    BOOL ok = ReadFile(file, bytes, sizeof(bytes) - 1, &read, nullptr);
    CloseHandle(file);
    if (!ok || !read) return;
    bytes[read] = 0;
    size_t line = 0, col = 0;
    wchar_t* output[2] = { version, commit };
    const size_t capacities[2] = { versionCount, commitCount };
    for (DWORD i = 0; i < read && line < 2; ++i) {
        if (bytes[i] == '\r') continue;
        if (bytes[i] == '\n') { line++; col = 0; continue; }
        if (col + 1 < capacities[line] && (unsigned char)bytes[i] < 0x80)
            output[line][col++] = (wchar_t)(unsigned char)bytes[i];
    }
}

void LogSystem(uint64_t intervalTicks, uint64_t procKernel, uint64_t procUser, bool procOk,
               uint64_t uiKernel, uint64_t uiUser, bool uiOk, const GpuSnapshot& gpu,
               const wchar_t* build, const wchar_t* commit, const wchar_t* buildTime,
               const wchar_t* adapter, HANDLE uiThread) {
    const uint64_t now = perf::Qpc();
    const double interval = (double)intervalTicks / Frequency();
    const double processors = (double)(std::max)(1u, (unsigned)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    const uint64_t procDelta = procOk && procKernel + procUser >= g_previousProcKernel + g_previousProcUser
        ? (procKernel + procUser) - (g_previousProcKernel + g_previousProcUser) : 0;
    const uint64_t uiDelta = uiOk && uiKernel + uiUser >= g_previousUiKernel + g_previousUiUser
        ? (uiKernel + uiUser) - (g_previousUiKernel + g_previousUiUser) : 0;
    double procPct = interval > 0 ? (double)procDelta / 10000000.0 / interval / processors * 100.0 : 0;
    double uiPct = interval > 0 ? (double)uiDelta / 10000000.0 / interval * 100.0 : 0;
    g_previousProcKernel = procKernel;
    g_previousProcUser = procUser;
    g_previousUiKernel = uiKernel;
    g_previousUiUser = uiUser;

    PROCESS_MEMORY_COUNTERS_EX pm{ sizeof(pm) };
    const bool memoryOk = GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm)) != FALSE;
    DWORD handles = 0;
    const bool handlesOk = GetProcessHandleCount(GetCurrentProcess(), &handles) != FALSE;

    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    const bool displayOk = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) != FALSE;
    wchar_t wallpaper[24] = L"static";
    if (g_externalWallpaper.load(std::memory_order_relaxed)) wcscpy_s(wallpaper, L"external");
    else if (g_nativeWallpaper.load(std::memory_order_relaxed)) wcscpy_s(wallpaper, L"native");

    std::wstring line;
    line.reserve(2048);
    line += L"{\"type\":\"system\",\"schema\":1,\"timestamp\":";
    AppendTimestamp(line);
    line += L",\"window_seconds\":";
    AppendNumber(line, interval, 3);
    line += L",\"diagnostics_enabled\":true,\"build_version\":";
    AppendQuoted(line, build[0] ? build : L"unavailable");
    line += L",\"commit\":";
    AppendQuoted(line, commit[0] ? commit : L"unavailable");
    line += L",\"executable_timestamp\":";
    AppendQuoted(line, buildTime[0] ? buildTime : L"unavailable");
    line += L",\"display\":";
    if (displayOk) {
        line += L"{\"width\":";
        AppendUnsigned(line, mode.dmPelsWidth);
        line += L",\"height\":";
        AppendUnsigned(line, mode.dmPelsHeight);
        line += L",\"refresh_hz\":";
        AppendUnsigned(line, mode.dmDisplayFrequency);
        line.push_back(L'}');
    } else {
        line += L"{\"status\":\"unavailable\",\"reason\":\"EnumDisplaySettingsW failed\"}";
    }
    line += L",\"selected_gpu\":";
    AppendQuoted(line, adapter[0] ? adapter : L"unavailable: graphics device not initialized");
    line += L",\"wallpaper_mode\":";
    AppendQuoted(line, wallpaper);
    line += L",\"native_decoder_running\":";
    line += g_decoderRunning.load(std::memory_order_relaxed) ? L"true" : L"false";
    line += L",\"glass_active\":";
    const bool glass = g_glassActive.load(std::memory_order_relaxed);
    line += glass ? L"true" : L"false";
    if (glass) {
        line += L",\"glass_capture_sessions\":";
        AppendUnsigned(line, g_glassCaptures.load(std::memory_order_relaxed));
        line += L",\"glass_surfaces\":";
        AppendUnsigned(line, g_glassSurfaces.load(std::memory_order_relaxed));
        line += L",\"glass_frames_in_window\":";
        const uint64_t captures = g_glassFrames.exchange(0, std::memory_order_relaxed);
        AppendUnsigned(line, captures - g_previousGlassFrames);
        g_previousGlassFrames = captures;
    } else {
        line += L",\"glass_measurement_status\":\"inactive\"";
    }
    line += L",\"active_animation_clocks\":";
    AppendUnsigned(line, g_activeClocks.load(std::memory_order_relaxed));
    line += L",\"animation_clock_threads\":";
    AppendUnsigned(line, g_clockCount.load(std::memory_order_relaxed));
    line += L",\"process_cpu_pct_total\":";
    if (procOk && interval > 0) AppendNumber(line, procPct, 2);
    else line += L"null";
    line += L",\"process_cpu_status\":";
    AppendQuoted(line, procOk ? L"measured" : L"GetProcessTimes failed");
    line += L",\"ui_thread_cpu_pct_one_core\":";
    if (uiOk && interval > 0) AppendNumber(line, uiPct, 2);
    else line += L"null";
    line += L",\"ui_thread_cpu_status\":";
    AppendQuoted(line, uiOk ? L"measured" : L"thread time unavailable");
    line += L",\"working_set_bytes\":";
    if (memoryOk) AppendUnsigned(line, pm.WorkingSetSize); else line += L"null";
    line += L",\"private_bytes\":";
    if (memoryOk) AppendUnsigned(line, pm.PrivateUsage); else line += L"null";
    line += L",\"commit_bytes\":";
    if (memoryOk) AppendUnsigned(line, pm.PagefileUsage); else line += L"null";
    line += L",\"handle_count\":";
    if (handlesOk) AppendUnsigned(line, handles); else line += L"null";
    line += L",\"gpu_3d_util_pct\":";
    AppendOptionalNumber(line, gpu.has3d, gpu.threeD, gpu.queryValid ? gpu.engineReason : gpu.queryReason);
    line += L",\"gpu_video_decode_util_pct\":";
    AppendOptionalNumber(line, gpu.hasDecode, gpu.decode, gpu.queryValid ? gpu.engineReason : gpu.queryReason);
    line += L",\"gpu_process_dedicated_bytes\":";
    if (gpu.hasDedicated) AppendUnsigned(line, gpu.dedicated); else line += L"null";
    line += L",\"gpu_process_dedicated_status\":";
    AppendQuoted(line, gpu.hasDedicated ? L"measured" : gpu.queryValid ? gpu.dedicatedReason : gpu.queryReason);
    line += L",\"gpu_process_shared_bytes\":";
    if (gpu.hasShared) AppendUnsigned(line, gpu.shared); else line += L"null";
    line += L",\"gpu_process_shared_status\":";
    AppendQuoted(line, gpu.hasShared ? L"measured" : gpu.queryValid ? gpu.sharedReason : gpu.queryReason);
    line += L",\"decode_duration_separate_us\":null,\"decode_duration_reason\":\"Media Foundation decode and RGB32 conversion are included in ReadSample; no separate stage timing is exposed\"";
    unsigned num = g_sourceNum.load(std::memory_order_relaxed);
    unsigned den = g_sourceDen.load(std::memory_order_relaxed);
    if (num && den && g_decoderRunning.load(std::memory_order_relaxed)) {
        line += L",\"source_fps\":";
        AppendNumber(line, (double)num / den, 3);
        line += L",\"decoded_width\":";
        AppendUnsigned(line, (uint64_t)(std::max)(0, g_videoW.load(std::memory_order_relaxed)));
        line += L",\"decoded_height\":";
        AppendUnsigned(line, (uint64_t)(std::max)(0, g_videoH.load(std::memory_order_relaxed)));
        line += L",\"selected_output_fps\":";
        AppendNumber(line, g_outputFps.load(std::memory_order_relaxed), 3);
    } else {
        line += L",\"source_fps\":null,\"source_fps_reason\":\"native decoder has not reported an active video stream\"";
    }
    line.push_back(L'}');
    Log(L"PERF_JSON %ls", line.c_str());

    (void)now;
    (void)uiThread;
}

void LogMetrics(uint64_t intervalTicks, const GpuSnapshot& gpu) {
    const double interval = (double)intervalTicks / Frequency();
    const uint64_t decoded = g_decoded.exchange(0, std::memory_order_relaxed);
    const uint64_t published = g_published.exchange(0, std::memory_order_relaxed);
    const uint64_t delivered = g_delivered.exchange(0, std::memory_order_relaxed);
    const uint64_t presented = g_presented.exchange(0, std::memory_order_relaxed);
    uint64_t dropped[perf::DropReasonCount]{};
    for (unsigned i = 0; i < perf::DropReasonCount; ++i)
        dropped[i] = g_dropped[i].exchange(0, std::memory_order_relaxed);

    std::wstring line;
    line.reserve(8192);
    line += L"{\"type\":\"metrics\",\"schema\":1,\"timestamp\":";
    AppendTimestamp(line);
    line += L",\"window_seconds\":";
    AppendNumber(line, interval, 3);
    const bool native = g_nativeWallpaper.load(std::memory_order_relaxed);
    const bool external = g_externalWallpaper.load(std::memory_order_relaxed);
    const bool reader = g_decoderRunning.load(std::memory_order_relaxed);
    line += L",\"decoded_fps\":";
    if (native && reader && interval > 0) AppendNumber(line, decoded / interval, 2); else line += L"null";
    line += L",\"published_fps\":";
    if (native && reader && interval > 0) AppendNumber(line, published / interval, 2); else line += L"null";
    line += L",\"delivered_fps\":";
    if (native && reader && interval > 0) AppendNumber(line, delivered / interval, 2); else line += L"null";
    line += L",\"presented_fps\":";
    if (native && reader && interval > 0) AppendNumber(line, presented / interval, 2); else line += L"null";
    line += L",\"frame_rates_status\":";
    AppendQuoted(line, native && reader ? L"measured from per-interval frame events" : L"unavailable: native reader inactive");
    line += L",\"dropped_by_frame_rate_limit\":";
    AppendUnsigned(line, dropped[perf::DropFrameRateLimit]);
    line += L",\"dropped_while_previous_message_pending\":";
    AppendUnsigned(line, dropped[perf::DropPendingFrame]);
    line += L",\"post_message_failures\":";
    AppendUnsigned(line, dropped[perf::DropPostFailure]);
    line += L",\"superseded_frames\":null,\"superseded_reason\":\"not inferred; publication acknowledgements and paint overlap are not sufficient to reliably identify replacement\"";
    line += L",\"glass_capture_frames\":";
    if (g_glassActive.load(std::memory_order_relaxed))
        AppendUnsigned(line, g_glassFrames.load(std::memory_order_relaxed) - g_previousGlassFrames);
    else
        line += L"null";
    line += L",\"gpu_engine_status\":";
    AppendQuoted(line, gpu.queryValid
        ? (gpu.has3d || gpu.hasDecode ? L"per-process engine instances available" : L"no matching engine instance")
        : gpu.queryReason);
    line += L",\"measurements\":[";
    for (unsigned i = 0; i < perf::MetricCount; ++i) {
        if (i) line.push_back(L',');
        AppendMetric(line, kMetricNames[i], g_metrics[i], g_previous[i]);
    }
    line += L"],\"ui_surfaces\":[";
    bool first = true;
    {
        std::lock_guard<std::mutex> lock(g_surfaceMutex);
        for (unsigned i = 0; i < kSurfaceSlots; ++i) {
            if (!g_surfaces[i].used) continue;
            const uint64_t d2d = g_surfaces[i].d2d.next.load(std::memory_order_relaxed);
            const uint64_t gpuCount = g_surfaces[i].gpu.next.load(std::memory_order_relaxed);
            if (d2d == g_previousSurface[i][0] && gpuCount == g_previousSurface[i][1]) continue;
            if (!first) line.push_back(L',');
            first = false;
            line += L"{\"class\":";
            AppendQuoted(line, g_surfaces[i].className);
            line += L",\"d2d\":";
            AppendMetric(line, L"duration", g_surfaces[i].d2d, g_previousSurface[i][0]);
            line += L",\"gpu\":";
            AppendMetric(line, L"duration", g_surfaces[i].gpu, g_previousSurface[i][1]);
            line.push_back(L'}');
        }
    }
    line += L"],\"ui_surface_paint\":";
    AppendMetric(line, L"duration", g_surfacePaint, g_previousSurfacePaint);
    line += L",\"gpu_video_decode_note\":\"nonzero VideoDecode engine use is evidence of decode activity in this process, not proof by itself that the wallpaper reader used DXVA\"";
    line.push_back(L'}');
    Log(L"PERF_JSON %ls", line.c_str());

    (void)external;
}

void ReportLoop() {
    GpuCounters gpuCounters;
    InitGpu(gpuCounters);
    wchar_t build[48]{}, commit[80]{}, buildTime[48]{}, adapter[128]{};
    ReadBuildInfo(build, _countof(build), commit, _countof(commit), buildTime, _countof(buildTime));
    {
        std::lock_guard<std::mutex> lock(g_adapterMutex);
        wcscpy_s(adapter, g_adapter);
    }
    HANDLE uiThread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, g_uiThread);
    uint64_t previousQpc = perf::Qpc();
    g_previousReportQpc = previousQpc;
    ProcessTimes(g_previousProcKernel, g_previousProcUser);
    ThreadTimes(uiThread, g_previousUiKernel, g_previousUiUser);

    for (;;) {
        DWORD wait = WaitForSingleObject(g_stop, kReportIntervalMs);
        if (wait == WAIT_FAILED) {
            Log(L"PERF_JSON {\"type\":\"error\",\"where\":\"WaitForSingleObject\",\"error\":%lu}", GetLastError());
            break;
        }
        uint64_t now = perf::Qpc();
        uint64_t intervalTicks = now - previousQpc;
        previousQpc = now;
        uint64_t procKernel = 0, procUser = 0, uiKernel = 0, uiUser = 0;
        bool procOk = ProcessTimes(procKernel, procUser);
        bool uiOk = ThreadTimes(uiThread, uiKernel, uiUser);
        GpuSnapshot snapshot = ReadGpu(gpuCounters);
        LogSystem(intervalTicks, procKernel, procUser, procOk, uiKernel, uiUser, uiOk,
            snapshot, build, commit, buildTime, adapter, uiThread);
        LogMetrics(intervalTicks, snapshot);
        if (wait == WAIT_OBJECT_0) break;
        if (wait != WAIT_TIMEOUT) {
            Log(L"PERF_JSON {\"type\":\"error\",\"where\":\"report_wait\",\"error\":%lu}", wait);
            break;
        }
    }

    if (uiThread) CloseHandle(uiThread);
    if (gpuCounters.query) PdhCloseQuery(gpuCounters.query);
}

}  // namespace

bool perf::Enabled() {
    return g_enabled.load(std::memory_order_relaxed);
}

uint64_t perf::Qpc() {
    LARGE_INTEGER q{};
    QueryPerformanceCounter(&q);
    return (uint64_t)q.QuadPart;
}

void perf::Record(Metric metric, uint64_t start, uint64_t end) {
    if (!Enabled() || end < start || metric >= MetricCount) return;
    RecordDuration(metric, end - start);
}

void perf::RecordDuration(Metric metric, uint64_t duration) {
    if (!Enabled() || metric >= MetricCount) return;
    StoreSample(g_metrics[metric], ToMicroseconds(duration));
}

void perf::DecodedFrame() {
    if (Enabled()) g_decoded.fetch_add(1, std::memory_order_relaxed);
}

void perf::PublishedFrame() {
    if (Enabled()) g_published.fetch_add(1, std::memory_order_relaxed);
}

void perf::DeliveredFrame(uint64_t publishedAt) {
    if (!Enabled()) return;
    g_delivered.fetch_add(1, std::memory_order_relaxed);
    if (publishedAt) Record(FrameDelivery, publishedAt, Qpc());
}

void perf::PresentedFrame(uint64_t frameId, uint64_t publishedAt) {
    if (!Enabled() || !frameId) return;
    const uint64_t previousId = g_lastPresentedId.load(std::memory_order_relaxed);
    if (frameId == previousId) return;
    const uint64_t now = Qpc();
    g_lastPresentedId.store(frameId, std::memory_order_relaxed);
    g_presented.fetch_add(1, std::memory_order_relaxed);
    if (publishedAt) Record(PublicationToPaint, publishedAt, now);
    const uint64_t previous = g_lastPresentedQpc.exchange(now, std::memory_order_relaxed);
    if (previous && now > previous) Record(PresentedFrameInterval, previous, now);
}

void perf::DroppedFrame(DropReason reason) {
    if (Enabled() && reason < DropReasonCount) g_dropped[reason].fetch_add(1, std::memory_order_relaxed);
}

void perf::SetVideoInfo(unsigned num, unsigned den, int width, int height, double fps) {
    if (!Enabled()) return;
    g_sourceNum.store(num, std::memory_order_relaxed);
    g_sourceDen.store(den, std::memory_order_relaxed);
    g_videoW.store(width, std::memory_order_relaxed);
    g_videoH.store(height, std::memory_order_relaxed);
    g_outputFps.store(fps, std::memory_order_relaxed);
}

void perf::ResetVideoInfo() {
    if (!Enabled()) return;
    g_sourceNum.store(0, std::memory_order_relaxed);
    g_sourceDen.store(0, std::memory_order_relaxed);
    g_videoW.store(0, std::memory_order_relaxed);
    g_videoH.store(0, std::memory_order_relaxed);
    g_outputFps.store(0, std::memory_order_relaxed);
}

void perf::SetNativeWallpaper(bool configured, bool decoderRunning) {
    if (!Enabled()) return;
    g_nativeWallpaper.store(configured, std::memory_order_relaxed);
    g_decoderRunning.store(decoderRunning, std::memory_order_relaxed);
}

void perf::SetExternalWallpaper(bool active) {
    if (Enabled()) g_externalWallpaper.store(active, std::memory_order_relaxed);
}

void perf::SetGlassState(bool active, unsigned captureSessions, unsigned surfaces) {
    if (!Enabled()) return;
    g_glassCaptures.store(captureSessions, std::memory_order_relaxed);
    g_glassSurfaces.store(surfaces, std::memory_order_relaxed);
    g_glassActive.store(active, std::memory_order_relaxed);
}

void perf::GlassFrameArrived() {
    if (Enabled()) g_glassFrames.fetch_add(1, std::memory_order_relaxed);
}

void perf::SetGpuAdapter(const wchar_t* name) {
    if (!Enabled()) return;
    std::lock_guard<std::mutex> lock(g_adapterMutex);
    wcscpy_s(g_adapter, name ? name : L"");
}

unsigned perf::RegisterSurface(HWND hwnd) {
    if (!Enabled() || !hwnd) return 0;
    wchar_t name[64]{};
    if (!GetClassNameW(hwnd, name, _countof(name))) wcscpy_s(name, L"unknown");
    std::lock_guard<std::mutex> lock(g_surfaceMutex);
    for (unsigned i = 0; i < kSurfaceSlots; ++i)
        if (g_surfaces[i].used && !_wcsicmp(g_surfaces[i].className, name)) return i + 1;
    for (unsigned i = 0; i < kSurfaceSlots; ++i) {
        if (g_surfaces[i].used) continue;
        g_surfaces[i].used = true;
        wcscpy_s(g_surfaces[i].className, name);
        return i + 1;
    }
    return 0;
}

void perf::RecordSurface(unsigned slot, bool gpu, uint64_t start, uint64_t end) {
    if (!Enabled() || !slot || slot > kSurfaceSlots || end < start) return;
    StoreSample(gpu ? g_surfaces[slot - 1].gpu : g_surfaces[slot - 1].d2d,
        ToMicroseconds(end - start));
    StoreSample(g_surfacePaint, ToMicroseconds(end - start));
}

void perf::Start() {
    wchar_t value[16]{};
    DWORD n = GetEnvironmentVariableW(L"WACOS_PERF_DIAGNOSTICS", value, _countof(value));
    if (!n || n >= _countof(value) || wcscmp(value, L"1")) return;
    if (g_enabled.exchange(true, std::memory_order_acq_rel)) return;
    g_uiThread = GetCurrentThreadId();
    g_startedQpc.store(Qpc(), std::memory_order_relaxed);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stop) {
        g_enabled = false;
        Log(L"PERF_JSON {\"type\":\"error\",\"where\":\"CreateEventW\",\"error\":%lu}", GetLastError());
        return;
    }
    try {
        g_reporter = std::thread(ReportLoop);
    } catch (const std::system_error& e) {
        g_enabled = false;
        CloseHandle(g_stop);
        g_stop = nullptr;
        Log(L"PERF_JSON {\"type\":\"error\",\"where\":\"start_reporter\",\"code\":%d}", e.code().value());
        return;
    }
    Log(L"PERF_JSON {\"type\":\"diagnostics\",\"enabled\":true,\"interval_ms\":%lu,\"report\":\"shell.log\",\"trigger\":\"WACOS_PERF_DIAGNOSTICS=1\"}",
        kReportIntervalMs);
}

void perf::Stop() {
    if (!Enabled()) return;
    if (g_stop) SetEvent(g_stop);
    if (g_reporter.joinable()) g_reporter.join();
    if (g_stop) { CloseHandle(g_stop); g_stop = nullptr; }
    g_enabled.store(false, std::memory_order_release);
}
