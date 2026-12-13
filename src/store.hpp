#pragma once
#include "common.hpp"
#include <functional>

struct StoreDownloadResult {
    bool ok = false;
    LocalWallpaper item;
    std::wstring errorMsg;
};

struct CategoryCount {
    std::string name;
    int count = 0;
};

class WallpaperStore {
public:
    using ProgressCb = std::function<void(uint64_t downloadedBytes, uint64_t totalBytes)>;

    WallpaperStore();

    std::wstring GetThumbDir() const { return thumbDir_; }
    std::vector<LocalWallpaper> ScanLocalAndBuiltin() const;
    bool EnsureVideoThumbnail(const LocalWallpaper& item, std::wstring& outThumbPath) const;
    bool DeleteLocalWallpaper(const LocalWallpaper& item);

    bool LoadOrFetchCatalog(std::vector<StoreEntry>& outEntries, std::vector<CategoryCount>& outCategories, bool forceRefresh = false);
    bool DownloadThumbnail(const StoreEntry& entry, std::wstring& outThumbPath);
    StoreDownloadResult DownloadStoreWallpaper(const StoreEntry& entry, ProgressCb onProgress = nullptr);

private:
    std::wstring dataDir_;
    std::wstring libraryDir_;
    std::wstring thumbDir_;
    std::wstring catalogPath_;
};
