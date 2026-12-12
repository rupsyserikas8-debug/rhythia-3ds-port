#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rhythia3ds {

struct BeatmapSummary {
    long long id = 0;
    std::string title;
    std::string ownerUsername;
    std::string status;
    std::string beatmapFile;
    std::string image;
    std::string previewSmall;
    std::string previewMedium;
    std::string previewLarge;
    std::string mapHash;
    int difficulty = 0;
    long long lengthMs = 0;
    long long playcount = 0;
    double starRating = 0.0;
    bool ranked = false;
    bool qualified = false;
    bool explicitContent = false;
    std::vector<std::string> tags;
};

struct BeatmapListPage {
    long long total = 0;
    long long viewPerPage = 0;
    long long currentPage = 0;
    std::vector<BeatmapSummary> beatmaps;
};

struct SkinAsset {
    std::string id;
    std::string assetType;
    std::string name;
    std::string fileName;
    std::string url;
    std::string previewUrl;
    std::string ownerUsername;
    std::string contentType;
    long long sizeBytes = 0;
    long long downloadCount = 0;
    std::vector<std::string> colors;
};

struct SkinAssetPage {
    long long total = 0;
    long long totalPages = 0;
    long long page = 0;
    long long itemsPerPage = 0;
    std::vector<SkinAsset> assets;
};

struct BeatmapQuery {
    int page = 1;
    std::string textFilter;
    long long creatorId = 0;
    std::string authorFilter;
    std::string tagsFilter;
    double minStars = 0.0;
    double maxStars = 0.0;
    std::string status = "RANKED";
    std::string sort = "newest";
    std::string sortDirection = "desc";
    bool showExplicit = false;
};

struct SkinQuery {
    std::string assetType = "rhs";
    int page = 1;
    int itemsPerPage = 24;
    std::string search;
    std::string sort = "newest";
    std::string sortDirection = "desc";
};

const char* apiBaseUrl();
std::string beatmapsEndpoint();
std::string skinAssetsEndpoint();
std::string buildGetBeatmapsRequest(const BeatmapQuery& query);
std::string buildGetSkinAssetsRequest(const SkinQuery& query);
bool parseBeatmapList(const std::string& jsonText, BeatmapListPage& out, std::string* error = nullptr);
bool parseSkinAssetList(const std::string& jsonText, SkinAssetPage& out, std::string* error = nullptr);

} // namespace rhythia3ds
