#pragma once
namespace face_native {
struct RuntimeFile { const wchar_t* name; const char* sha256; };
inline constexpr RuntimeFile runtimeFiles[] = {
    {L"wm-core.dll", "286adcc163970a9a6d21c4e6962e83ccdfe10647c9fc562c33ba72a57e71540b"},
    {L"wm-common.dll", "7db1756f9c233325bf81e5567b4a817470c68143d929253eb6f3f08620d1927b"},
    {L"wm-lang.dll", "b4b34e62be9cfca501baec19376620e92050684062426346015a070ecb6770a7"},
    {L"wm-skin.dll", "babaf2ed5bf2eafcc48a0ef3681a289b62237f506503a5dd977a1af5703d4625"},
    {L"wm-update.dll", "8c025d3f4a2dc06dac44cb79491ae0edb25fe6175d3f199464a8178d8013b665"},
    {L"mfc90.dll", "8db1eb12ae13e0699fbbe9fde717465c8b3df9e760a74e1b0ba2f7f1ad46b9e4"},
    {L"mfc90u.dll", "c29901a0e404d9943921cdf8fee4d627994c7643baf08c5e299aca6efbf30d36"},
    {L"mfcm90.dll", "adc945fbd0daeb2619bec2c300ce0e35ee186e69da6a84c73b402a64983fbf22"},
    {L"mfcm90u.dll", "89a65c7222221a3cb00aa24f6c926745dbd25604b2b7d5073068cd86ac597190"},
    {L"msvcm90.dll", "47b4e80f1173532365fceedaeeb495bdaefac4d362eb62bb92f4fea589d2c104"},
    {L"msvcp90.dll", "b3f4fda27430acc6d6bc1c3cbd518b9cae5ba0f22ab8917578a7f16270f94c8b"},
    {L"msvcr90.dll", "5330682ae9c08e5f2e30c5e256b91028389bbbddaa8c38950df76616fca854ff"},
    {L"Microsoft.VC90.CRT.manifest", "d1be5e9c7bee9a892b48bf4933c197dacb549e87abf6cf3e0c7cd9b46e056cba"},
    {L"Microsoft.VC90.MFC.manifest", "e751fc3aff33304bb4e420e429086cf8bbd67cf826cd2caeec1456c193c7a30c"},
};
}
