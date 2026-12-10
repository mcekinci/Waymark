#pragma once
#include "../services/startup_services.hpp"
#include "../image-metadata/image_metadata.hpp"

namespace startup_owner {
struct ServiceImages {
 std::wstring executable,payload;
};
struct ServiceProof {
 startup_core::Safety safety;
 std::shared_ptr<image_metadata::Lease> executable,payload;
 std::optional<image_metadata::Facts> facts;
 std::wstring publisher,reason;
};
ServiceImages serviceImages(const startup_services::Entry&,const std::wstring& windows,bool forChange=true);
bool microsoftPublisher(const image_metadata::Facts&);
bool servicePublisher(const image_metadata::Facts&,bool windowsHost);
ServiceProof verifyService(const startup_services::Entry&,const startup_services::Cancel& cancel={});
}
