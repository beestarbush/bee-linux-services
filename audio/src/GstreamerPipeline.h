#pragma once

#include "PreloadCache.h"

#include <gst/gst.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace bee::audio
{

enum class PipelineOutcome
{
    Running,
    EndOfStream,
    Error,
};

// Encapsulates a single GStreamer playback pipeline (fdsrc or appsrc -> decodebin -> volume -> sink).
class GstreamerPipeline
{
  public:
    static void initializeAndVerifyElements(const std::string& sinkName);

    GstreamerPipeline() = default;
    GstreamerPipeline(const std::string& sinkName, int sourceFileDescriptor, double linearVolume);
    GstreamerPipeline(const std::string& sinkName, AudioBytes preloadedBytes, double linearVolume);

    bool isActive() const
    {
        return pipeline_ != nullptr && bus_ != nullptr;
    }
    int pollFileDescriptor() const;
    void setLinearVolume(double linearVolume) const;
    PipelineOutcome pollOutcome(std::string& errorDetailOut) const;

  private:
    static void disposePipeline(GstElement* pipeline);
    void buildAndStart(const std::string& sourceElementSpec,
                       const std::string& sinkName,
                       int sourceFileDescriptor,
                       AudioBytes preloadedBytes,
                       double linearVolume);

    std::unique_ptr<GstElement, decltype(&disposePipeline)> pipeline_{nullptr, disposePipeline};
    std::unique_ptr<GstBus, decltype(&gst_object_unref)> bus_{nullptr, gst_object_unref};
};

} // namespace bee::audio
