#pragma once

#include <windows.h>
#include <cstdint>

namespace perf {

enum Metric : unsigned {
    MfReadSample,
    CpuFrameCopy,
    FramePublication,
    FrameDelivery,
    PublicationToPaint,
    PresentedFrameInterval,
    StretchDibits,
    DesktopIconRender,
    DesktopPaint,
    LayeredDesktopPaint,
    UiSurfacePaint,
    GpuSurfacePaint,
    GlassCaptureToCompose,
    GlassComposition,
    MetricCount
};

enum DropReason : unsigned {
    DropFrameRateLimit,
    DropPendingFrame,
    DropPostFailure,
    DropReasonCount
};

bool Enabled();
uint64_t Qpc();
void Record(Metric metric, uint64_t start, uint64_t end);
void RecordDuration(Metric metric, uint64_t duration);

void DecodedFrame();
void PublishedFrame();
void DeliveredFrame(uint64_t publishedAt);
void PresentedFrame(uint64_t frameId, uint64_t publishedAt);
void DroppedFrame(DropReason reason);

void SetVideoInfo(unsigned sourceNumerator, unsigned sourceDenominator, int width, int height, double outputFps);
void ResetVideoInfo();
void SetNativeWallpaper(bool configured, bool decoderRunning);
void SetExternalWallpaper(bool active);
void SetGlassState(bool active, unsigned captureSessions, unsigned surfaces);
void GlassFrameArrived();
void SetGpuAdapter(const wchar_t* name);

unsigned RegisterSurface(HWND hwnd);
void RecordSurface(unsigned slot, bool gpu, uint64_t start, uint64_t end);

void Start();
void Stop();

}  // namespace perf
