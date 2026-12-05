// Test stand-in for the generated payload table (tools/build_fast_payload.py writes the real one): a few rows are enough for the window fixtures.
static const wchar_t payloadIdentity[]=L"6a98b1b8c611619654511d72";
static const PayloadCab payloadCabs[]={
{200,L"File Manager"},
{201,L"core tools"},
{202,L"network drivers"},
};
static const PayloadFile payloadFiles[]={
{L"Apps\\Files\\ARM64\\WaymarkFileManager.exe",L"ae3f893c7c2254a752b1572bc8c671e995e3c44a73003f383bfa8fa1b2419fd2",290304ULL,0,3},
{L"Apps\\Files\\ARM64\\WaymarkToolkit.exe",L"b90186c26d9ca2907beebb302b9a9db9f76bc6d67e853e996f1192b4a609abfe",293376ULL,0,3},
{L"Apps\\Files\\X64\\Waymark.exe",L"c466e219f79f09b46b129c129d4714ed5d277e1b24cc393a2751fc8d51529835",60416ULL,0,2},
{L"Apps\\Files\\X64\\WaymarkFileManager.exe",L"003ce7e048d6d8a79d23145f1a3e7d979b95ce7906e88193f0726b21712835b0",1122816ULL,0,2},
{L"Apps\\Files\\X64\\WaymarkToolkit.exe",L"ea0f344d0dd35e9f7e1774f2da11dea1522baba8ff3f7104dd1122a69d25c614",1125376ULL,0,2},
{L"Apps\\Files\\X86\\Waymark.exe",L"b96a71600c55ba6a6b1e265555aa5dac7b9997f96e40fa2461129b3c7f42633c",82944ULL,0,1},
{L"THIRD-PARTY-NOTICES.txt",L"26c9e0f7251107f0b1b7b7c5c1dd233f95243ab71194555909e6af0e3ca0fa58",2808ULL,1,0},
{L"Drivers\\Network\\COVERAGE.md",L"9313ee650ac442e67812de8e00d9439b108bc35bfb96feba78472c6e0df9c102",6981ULL,2,0},
{L"Drivers\\Network\\PROVENANCE.json",L"895a091f474a60f542bf2a250eb49e182bc8dfb53a06c232709671d107315576",183139ULL,2,0},
};
