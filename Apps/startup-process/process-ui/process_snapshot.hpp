#pragma once
#include "controller.hpp"
#include <processsnapshot.h>
namespace processes_ui {
struct SnapshotApi {
 decltype(&PssCaptureSnapshot) capture=nullptr;decltype(&PssFreeSnapshot) release=nullptr;decltype(&PssWalkMarkerCreate) marker=nullptr;decltype(&PssWalkMarkerFree) releaseMarker=nullptr;decltype(&PssWalkSnapshot) walk=nullptr;decltype(&PssQuerySnapshot) query=nullptr;
 bool available()const{return capture&&release&&marker&&releaseMarker&&walk;}
};
struct SnapshotOwner {const SnapshotApi& api;HPSS snapshot=nullptr;HPSSWALK marker=nullptr;
 explicit SnapshotOwner(const SnapshotApi& value):api(value){}SnapshotOwner(const SnapshotOwner&)=delete;SnapshotOwner& operator=(const SnapshotOwner&)=delete;
 DWORD close(){DWORD error=0;if(marker){const auto owned=marker;marker=nullptr;error=api.releaseMarker(owned);}if(snapshot){const auto owned=snapshot;snapshot=nullptr;const auto result=api.release(GetCurrentProcess(),owned);if(!error)error=result;}return error;}
 ~SnapshotOwner(){close();}
};
SnapshotApi snapshotApi();
PaneData processHandles(HANDLE,Identity,const std::shared_ptr<Operation>&,const SnapshotApi&);
}
