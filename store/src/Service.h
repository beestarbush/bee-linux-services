#pragma once

#include "Config.h"
#include "DataRepository.h"
#include "FileRepository.h"

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <memory>
#include <string>

namespace bee::store
{

class Service
{
  public:
    Service(sdbus::IConnection& connection, Config config);

    void registerInterfaces(sdbus::IObject& object);

  private:
    std::uint32_t currentCallerUid() const;
    void checkAcl(const std::string& collection, bool write) const;
    const FileCollectionConfig& requireFileCollection(const std::string& collection, bool write) const;
    void requireDataCollection(const std::string& collection, bool write) const;

    sdbus::IConnection& connection_;
    Config config_;
    std::unique_ptr<FileRepository> files_;
    std::unique_ptr<DataRepository> data_;
    sdbus::IObject* object_ = nullptr;
    std::unique_ptr<sdbus::IProxy> dbusProxy_;
    std::uint64_t startedAt_;
};

} // namespace bee::store
