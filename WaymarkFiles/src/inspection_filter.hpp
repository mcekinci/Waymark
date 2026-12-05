#pragma once
// Inspection is a view restriction only; it never changes attributes or file contents.
inline bool InspectionMatches(unsigned preset,bool directory,bool hiddenOrSystem,unsigned long long bytes) {
    switch(preset) {
    case 1:return directory;
    case 2:return !directory;
    case 3:return hiddenOrSystem;
    case 4:return !directory && bytes>=100ull*1024*1024;
    default:return true;
    }
}
