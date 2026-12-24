#include "Service.h"
#include "DbusHelper.h"
#include "Time.h"
#include "Version.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <unistd.h>

namespace bee::health
{
namespace
{
constexpr auto kReadInterface = "org.bee.Health.Read";
constexpr auto kPeerTimeout = std::chrono::milliseconds(500);
} // namespace

Service::Service(sdbus::IConnection& connection, Config config)
    : connection_(connection),
      config_(std::move(config)),
      startedAt_(common::nowUnixSeconds()),
      monotonicStart_(std::chrono::steady_clock::now())
{
    if (!config_.thermalFile.empty()) {
        checks_["cpu-temp"] = CheckState{"cpu-temp", "unknown", "", "C", std::numeric_limits<double>::quiet_NaN(), startedAt_};
    }
    for (const auto& peer : config_.peers) {
        checks_["peer/" + peer.id] = CheckState{"peer/" + peer.id, "unknown", "", "", std::numeric_limits<double>::quiet_NaN(), startedAt_};
    }
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    object_ = &object;

    common::registerCommonInterface(
        object,
        "health",
        common::kVersion,
        [this] {
            return common::HealthResult{"ok", "", startedAt_};
        },
        [] {
            return std::vector<common::SelfTestEntry>{
                common::SelfTestEntry{"health-monitor", "ok", "active"},
            };
        });

    object.addVTable(
              sdbus::registerMethod("Snapshot").withOutputParamNames("overall", "checks").implementedAs([this] {
                  return snapshot();
              }),
              sdbus::registerMethod("Facts").withOutputParamNames("os_version", "build", "hostname", "uptime_s").implementedAs([this] {
                  return facts();
              }),
              sdbus::registerMethod("RunSelfTest").withInputParamNames("ids").withOutputParamNames("results").implementedAs([this](std::vector<std::string> ids) {
                  return runSelfTest(ids);
              }),
              sdbus::registerSignal("CheckChanged").withParameters<std::string, std::string>("id", "status"))
        .forInterface(kReadInterface);
}

void Service::setCheck(const std::string& id, const std::string& newStatus, const std::string& detail, double value)
{
    auto& channel = checks_[id];
    channel.id = id;
    const bool statusChanged = channel.status != newStatus;
    if (statusChanged) {
        channel.status = newStatus;
        channel.since = common::nowUnixSeconds();
    }
    channel.detail = detail;
    channel.value = value;
    if (statusChanged && object_) {
        object_->emitSignal("CheckChanged").onInterface(kReadInterface).withArguments(id, newStatus);
    }
}

void Service::evaluateThermal()
{
    if (config_.thermalFile.empty())
        return;
    std::ifstream in(config_.thermalFile);
    double milliC = 0.0;
    if (!in || !(in >> milliC) || !std::isfinite(milliC)) {
        setCheck("cpu-temp", "unknown", "thermal zone unreadable", std::numeric_limits<double>::quiet_NaN());
        return;
    }
    // Hysteresis: enter warn at >= warnTempC (85 C), stay in warn until <= recoverTempC (80 C)
    // so temperature jitter around the threshold does not flap incidents.
    const double tempC = milliC / 1000.0;
    const std::string prev = checks_["cpu-temp"].status;
    std::string next = "ok";
    if (tempC >= config_.warnTempC)
        next = "warn";
    else if (prev == "warn" && tempC > config_.recoverTempC)
        next = "warn";
    setCheck("cpu-temp", next, next == "warn" ? "above threshold" : "", tempC);
}

void Service::evaluatePeers()
{
    for (const auto& peer : config_.peers) {
        const std::string id = "peer/" + peer.id;
        try {
            auto proxy = sdbus::createProxy(connection_, sdbus::ServiceName{peer.busName}, sdbus::ObjectPath{peer.objectPath});
            common::HealthResult health;
            proxy->callMethod("Health")
                .onInterface(common::kServiceInterface)
                .withTimeout(kPeerTimeout)
                .storeResultsTo(health);

            const auto& [st, detail, since] = health;
            (void)since;
            if (st == "ok")
                setCheck(id, "ok", detail, 1.0);
            else if (st == "degraded")
                setCheck(id, "warn", detail, 0.5);
            else
                setCheck(id, peer.required ? "fail" : "warn", detail, 0.0);
        } catch (const sdbus::Error& error) {
            setCheck(id, peer.required ? "fail" : "unknown", error.getMessage(), std::numeric_limits<double>::quiet_NaN());
        }
    }
}

std::tuple<std::string, std::vector<Service::WireCheck>> Service::snapshot()
{
    evaluateThermal();
    evaluatePeers();
    std::string overall = "ok";
    std::vector<WireCheck> out;
    for (const auto& [id, channel] : checks_) {
        if (channel.status == "fail")
            overall = "fail";
        else if ((channel.status == "warn" || channel.status == "unknown") && overall == "ok")
            overall = "warn";
        out.emplace_back(channel.id, channel.status, channel.detail, channel.unit, channel.value, channel.since);
    }
    return {overall, out};
}

std::tuple<std::string, std::string, std::string, std::uint64_t> Service::facts() const
{
    char host[128] = "unknown";
    (void)gethostname(host, sizeof(host) - 1);
    const auto uptime = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                                       std::chrono::steady_clock::now() - monotonicStart_)
                                                       .count());
    return {"bee-linux", common::kVersion, std::string(host), uptime};
}

std::vector<sdbus::Struct<std::string, std::string, std::string>> Service::runSelfTest(
    const std::vector<std::string>& ids)
{
    using Result = sdbus::Struct<std::string, std::string, std::string>;
    std::vector<Result> results;
    for (const auto& peer : config_.peers) {
        if (!ids.empty() && std::find(ids.begin(), ids.end(), peer.id) == ids.end())
            continue;
        try {
            auto proxy = sdbus::createProxy(connection_, sdbus::ServiceName{peer.busName}, sdbus::ObjectPath{peer.objectPath});
            std::vector<common::SelfTestEntry> peerResults;
            proxy->callMethod("SelfTest")
                .onInterface(common::kServiceInterface)
                .withTimeout(kPeerTimeout)
                .storeResultsTo(peerResults);

            for (const auto& [checkId, status, detail] : peerResults) {
                results.emplace_back(peer.id + "/" + checkId, status, detail);
            }
        } catch (const sdbus::Error& error) {
            results.emplace_back(peer.id, "unknown", error.getMessage());
        }
    }
    return results;
}

} // namespace bee::health
