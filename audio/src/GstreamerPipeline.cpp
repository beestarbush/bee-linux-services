#include "GstreamerPipeline.h"

#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace bee::audio
{

void GstreamerPipeline::disposePipeline(GstElement* pipeline)
{
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(pipeline);
}

void GstreamerPipeline::initializeAndVerifyElements(const std::string& sinkName)
{
    gst_init(nullptr, nullptr);
    for (const auto* elementName :
         {"fdsrc", "appsrc", "decodebin", "audioconvert", "audioresample", "volume", sinkName.c_str()}) {
        auto* factory = gst_element_factory_find(elementName);
        if (!factory) {
            throw std::runtime_error(std::string("missing GStreamer element: ") + elementName);
        }
        gst_object_unref(factory);
    }
}

GstreamerPipeline::GstreamerPipeline(const std::string& sinkName,
                                     int sourceFileDescriptor,
                                     double linearVolume)
{
    if (lseek(sourceFileDescriptor, 0, SEEK_SET) < 0) {
        throw std::system_error(errno, std::generic_category(), "seek audio source");
    }
    buildAndStart("fdsrc name=input", sinkName, sourceFileDescriptor, nullptr, linearVolume);
}

GstreamerPipeline::GstreamerPipeline(const std::string& sinkName,
                                     AudioBytes preloadedBytes,
                                     double linearVolume)
{
    buildAndStart("appsrc name=input", sinkName, -1, std::move(preloadedBytes), linearVolume);
}

void GstreamerPipeline::buildAndStart(const std::string& sourceElementSpec,
                                      const std::string& sinkName,
                                      int sourceFileDescriptor,
                                      AudioBytes preloadedBytes,
                                      double linearVolume)
{
    GError* parseError = nullptr;
    const std::string description = sourceElementSpec +
                                    " ! decodebin caps=audio/x-raw ! "
                                    "audioconvert ! audioresample ! volume name=gain ! " +
                                    sinkName + " sync=true";

    pipeline_.reset(gst_parse_launch(description.c_str(), &parseError));
    std::unique_ptr<GError, decltype(&g_error_free)> error{parseError, g_error_free};
    if (error || !pipeline_) {
        throw std::runtime_error(error ? error->message : "could not create audio pipeline");
    }

    auto* input = gst_bin_get_by_name(GST_BIN(pipeline_.get()), "input");
    if (preloadedBytes) {
        // Keep the shared AudioBytes buffer alive until GStreamer releases the wrapped GstBuffer,
        // allowing multiple concurrent PlayPreloaded pipelines to read the same memory safely.
        auto* keeper = new AudioBytes(preloadedBytes);
        auto* buffer = gst_buffer_new_wrapped_full(
            GST_MEMORY_FLAG_READONLY,
            const_cast<std::uint8_t*>(preloadedBytes->data()),
            preloadedBytes->size(),
            0,
            preloadedBytes->size(),
            keeper,
            [](gpointer data) {
                delete static_cast<AudioBytes*>(data);
            });

        GstFlowReturn pushResult = GST_FLOW_OK;
        g_signal_emit_by_name(input, "push-buffer", buffer, &pushResult);
        gst_buffer_unref(buffer);
        if (pushResult != GST_FLOW_OK) {
            gst_object_unref(input);
            throw std::runtime_error("could not queue preloaded audio buffer");
        }

        GstFlowReturn eosResult = GST_FLOW_OK;
        g_signal_emit_by_name(input, "end-of-stream", &eosResult);
    }
    else {
        g_object_set(input, "fd", sourceFileDescriptor, nullptr);
    }
    gst_object_unref(input);

    setLinearVolume(linearVolume);
    bus_.reset(gst_element_get_bus(pipeline_.get()));

    if (gst_element_set_state(pipeline_.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        throw std::runtime_error("could not start audio pipeline");
    }
}

int GstreamerPipeline::pollFileDescriptor() const
{
    GPollFD pollDescriptor{};
    gst_bus_get_pollfd(bus_.get(), &pollDescriptor);
    return pollDescriptor.fd;
}

void GstreamerPipeline::setLinearVolume(double linearVolume) const
{
    if (!pipeline_) {
        return;
    }
    auto* volumeElement = gst_bin_get_by_name(GST_BIN(pipeline_.get()), "gain");
    g_object_set(volumeElement, "volume", linearVolume, nullptr);
    gst_object_unref(volumeElement);
}

PipelineOutcome GstreamerPipeline::pollOutcome(std::string& errorDetailOut) const
{
    if (!bus_) {
        return PipelineOutcome::Running;
    }

    const auto terminal = static_cast<GstMessageType>(GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
    std::unique_ptr<GstMessage, decltype(&gst_message_unref)> message{
        gst_bus_pop_filtered(bus_.get(), terminal),
        gst_message_unref};
    if (!message) {
        return PipelineOutcome::Running;
    }

    if (GST_MESSAGE_TYPE(message.get()) == GST_MESSAGE_ERROR) {
        GError* detail = nullptr;
        gst_message_parse_error(message.get(), &detail, nullptr);
        std::unique_ptr<GError, decltype(&g_error_free)> error{detail, g_error_free};
        errorDetailOut = error ? error->message : "unknown GStreamer error";
        return PipelineOutcome::Error;
    }

    return PipelineOutcome::EndOfStream;
}

} // namespace bee::audio
