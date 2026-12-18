/* In-memory SD card for the host sim (include/sd_backend.h). Files are strings; the free space is a number the
   tests set, shrunk by every write and grown by every delete. */

#include "sd_backend.h"
#include <map>
#include <string>
#include <vector>

std::map<std::string, std::string> hostSdFiles;
bool hostSdPresent = false;       // a card is in the slot
bool hostSdFailWrites = false;    // the card accepts the mount but refuses writes
int64_t hostSdFree = 8000000000LL;
bool hostSdBadRead = false, hostSdTaskFail = false;
static bool mountedFlag = false;
static std::vector<std::string> handles;
uint32_t hostSdOpens = 0;

void hostSdReset() {
    hostSdFiles.clear();
    hostSdBadRead = hostSdTaskFail = false;
    hostSdPresent = false;
    hostSdFailWrites = false;
    hostSdFree = 8000000000LL;
    mountedFlag = false;
    handles.clear();
    hostSdOpens = 0;
}

bool sdbMount() {
    if (!hostSdPresent) return false;
    mountedFlag = true;
    return true;
}

void sdbUnmount() {
    mountedFlag = false;
    handles.clear();
}

bool sdbMounted() { return mountedFlag && hostSdPresent; }
uint64_t sdbFreeBytes() { return hostSdFree < 0 ? 0 : (uint64_t)hostSdFree; }

int sdbOpen(const char* path, uint32_t* sizeOut) {
    if (!sdbMounted() || hostSdFailWrites) return -1;
    hostSdOpens++;
    const std::string& content = hostSdFiles[path];
    if (sizeOut != nullptr) *sizeOut = (uint32_t)content.size();
    handles.push_back(path);
    return (int)handles.size() - 1;
}

bool sdbWrite(int handle, const uint8_t* data, size_t length) {
    if (!sdbMounted() || hostSdFailWrites || handle < 0 || handle >= (int)handles.size()) return false;
    hostSdFiles[handles[handle]].append((const char*)data, length);
    hostSdFree -= (int64_t)length;
    return true;
}

void sdbFlush(int) {}
void sdbClose(int) {}

bool sdbOldest(const char* dir, char* nameOut, size_t size) {
    const std::string prefix = std::string(dir) + "/";
    std::string best;
    for (const auto& f : hostSdFiles) {
        if (f.first.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string name = f.first.substr(prefix.size());
        if (best.empty() || name < best) best = name;
    }
    if (best.empty()) return false;
    snprintf(nameOut, size, "%s", best.c_str());
    return true;
}

bool sdbRemove(const char* path) {
    auto it = hostSdFiles.find(path);
    if (it == hostSdFiles.end()) return false;
    hostSdFree += (int64_t)it->second.size() + 100000000LL;  // a deleted log frees more than its text: stands for a big file
    hostSdFiles.erase(it);
    return true;
}

bool sdbStartTask(void (*)()) { return !hostSdTaskFail; }

bool sdbMatches(const char* path, uint32_t offset, const uint8_t* data, size_t length) {
    const auto it = hostSdFiles.find(path);
    return !hostSdBadRead && it != hostSdFiles.end() && offset <= it->second.size() &&
           it->second.compare(offset, length, (const char*)data, length) == 0;
}
