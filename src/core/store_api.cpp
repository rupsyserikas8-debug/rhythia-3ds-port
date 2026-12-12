#include "store_api.hpp"

#include "json.hpp"

namespace rhythia3ds {
namespace {

JsonValue strVal(const std::string& s) {
    JsonValue v;
    v.type = JsonValue::Type::String;
    v.str = s;
    return v;
}

JsonValue numVal(double d) {
    JsonValue v;
    v.type = JsonValue::Type::Number;
    v.number = d;
    return v;
}

JsonValue boolVal(bool b) {
    JsonValue v;
    v.type = JsonValue::Type::Bool;
    v.boolean = b;
    return v;
}

std::vector<std::string> strArray(const JsonValue* v) {
    std::vector<std::string> out;
    if (v && v->type == JsonValue::Type::Array) {
        for (const auto& e : v->array) {
            if (e.type == JsonValue::Type::String) out.push_back(e.str);
        }
    }
    return out;
}

bool parseRoot(const std::string& jsonText, JsonValue& root, std::string* error) {
    std::string jsonError;
    if (!parseJson(jsonText, root, &jsonError)) {
        if (error) *error = "store JSON: " + jsonError;
        return false;
    }
    if (root.type != JsonValue::Type::Object) {
        if (error) *error = "store response is not an object";
        return false;
    }
    if (const JsonValue* err = root.find("error")) {
        if (error) *error = err->asString("store error");
        return false;
    }
    return true;
}

} // namespace

const char* apiBaseUrl() { return "https://production.rhythia.com"; }

std::string beatmapsEndpoint() { return std::string(apiBaseUrl()) + "/api/getBeatmaps"; }

std::string skinAssetsEndpoint() { return std::string(apiBaseUrl()) + "/api/getSkinAssets"; }

std::string buildGetBeatmapsRequest(const BeatmapQuery& query) {
    JsonValue body;
    body.type = JsonValue::Type::Object;
    body.object.emplace_back("session", strVal(""));
    body.object.emplace_back("page", numVal(query.page));
    body.object.emplace_back("textFilter", strVal(query.textFilter));
    if (query.creatorId > 0) {
        body.object.emplace_back("creator", numVal(static_cast<double>(query.creatorId)));
    }
    body.object.emplace_back("authorFilter", strVal(query.authorFilter));
    body.object.emplace_back("tagsFilter", strVal(query.tagsFilter));
    body.object.emplace_back("minStars", numVal(query.minStars));
    body.object.emplace_back("maxStars", numVal(query.maxStars));
    body.object.emplace_back("status", strVal(query.status));
    body.object.emplace_back("sort", strVal(query.sort));
    body.object.emplace_back("sortDirection", strVal(query.sortDirection));
    body.object.emplace_back("showExplicit", boolVal(query.showExplicit));
    return jsonStringify(body);
}

std::string buildGetSkinAssetsRequest(const SkinQuery& query) {
    JsonValue body;
    body.type = JsonValue::Type::Object;
    body.object.emplace_back("assetType", strVal(query.assetType));
    body.object.emplace_back("page", numVal(query.page));
    long long perPage = query.itemsPerPage;
    if (perPage < 1) perPage = 1;
    if (perPage > 48) perPage = 48;
    body.object.emplace_back("itemsPerPage", numVal(static_cast<double>(perPage)));
    if (!query.search.empty()) body.object.emplace_back("search", strVal(query.search));
    body.object.emplace_back("sort", strVal(query.sort));
    body.object.emplace_back("sortDirection", strVal(query.sortDirection));
    return jsonStringify(body);
}

bool parseBeatmapList(const std::string& jsonText, BeatmapListPage& out, std::string* error) {
    out = BeatmapListPage{};
    JsonValue root;
    if (!parseRoot(jsonText, root, error)) return false;
    if (const JsonValue* v = root.find("total")) out.total = v->asInt();
    if (const JsonValue* v = root.find("viewPerPage")) out.viewPerPage = v->asInt();
    if (const JsonValue* v = root.find("currentPage")) out.currentPage = v->asInt();
    const JsonValue* arr = root.find("beatmaps");
    if (!arr || arr->type != JsonValue::Type::Array) {
        if (error) *error = "store response missing beatmaps array";
        return false;
    }
    for (const auto& item : arr->array) {
        BeatmapSummary b;
        if (const JsonValue* v = item.find("id")) b.id = v->asInt();
        if (const JsonValue* v = item.find("title")) b.title = v->asString();
        if (const JsonValue* v = item.find("ownerUsername")) b.ownerUsername = v->asString();
        if (const JsonValue* v = item.find("status")) b.status = v->asString();
        if (const JsonValue* v = item.find("beatmapFile")) b.beatmapFile = v->asString();
        if (const JsonValue* v = item.find("image")) b.image = v->asString();
        if (const JsonValue* v = item.find("mapHash")) b.mapHash = v->asString();
        if (const JsonValue* v = item.find("difficulty")) b.difficulty = static_cast<int>(v->asInt());
        if (const JsonValue* v = item.find("length")) b.lengthMs = v->asInt();
        if (const JsonValue* v = item.find("playcount")) b.playcount = v->asInt();
        if (const JsonValue* v = item.find("starRating")) b.starRating = v->asNumber();
        if (const JsonValue* v = item.find("ranked")) b.ranked = v->type == JsonValue::Type::Bool && v->boolean;
        if (const JsonValue* v = item.find("qualified")) {
            b.qualified = v->type == JsonValue::Type::Bool && v->boolean;
        }
        if (const JsonValue* v = item.find("explicit")) {
            b.explicitContent = v->type == JsonValue::Type::Bool && v->boolean;
        }
        if (const JsonValue* v = item.find("tags")) b.tags = strArray(v);
        if (const JsonValue* p = item.find("previewImage")) {
            if (const JsonValue* s = p->find("small")) b.previewSmall = s->asString();
            if (const JsonValue* s = p->find("medium")) b.previewMedium = s->asString();
            if (const JsonValue* s = p->find("large")) b.previewLarge = s->asString();
        }
        out.beatmaps.push_back(std::move(b));
    }
    return true;
}

bool parseSkinAssetList(const std::string& jsonText, SkinAssetPage& out, std::string* error) {
    out = SkinAssetPage{};
    JsonValue root;
    if (!parseRoot(jsonText, root, error)) return false;
    if (const JsonValue* v = root.find("total")) out.total = v->asInt();
    if (const JsonValue* v = root.find("totalPages")) out.totalPages = v->asInt();
    if (const JsonValue* v = root.find("page")) out.page = v->asInt();
    if (const JsonValue* v = root.find("itemsPerPage")) out.itemsPerPage = v->asInt();
    const JsonValue* arr = root.find("assets");
    if (!arr || arr->type != JsonValue::Type::Array) {
        if (error) *error = "store response missing assets array";
        return false;
    }
    for (const auto& item : arr->array) {
        SkinAsset a;
        if (const JsonValue* v = item.find("id")) a.id = v->asString();
        if (const JsonValue* v = item.find("assetType")) a.assetType = v->asString();
        if (const JsonValue* v = item.find("name")) a.name = v->asString();
        if (const JsonValue* v = item.find("fileName")) a.fileName = v->asString();
        if (const JsonValue* v = item.find("url")) a.url = v->asString();
        if (const JsonValue* v = item.find("previewUrl")) a.previewUrl = v->asString();
        if (const JsonValue* v = item.find("contentType")) a.contentType = v->asString();
        if (const JsonValue* v = item.find("sizeBytes")) a.sizeBytes = v->asInt();
        if (const JsonValue* v = item.find("downloadCount")) a.downloadCount = v->asInt();
        if (const JsonValue* v = item.find("colors")) a.colors = strArray(v);
        if (const JsonValue* owner = item.find("owner")) {
            if (const JsonValue* u = owner->find("username")) a.ownerUsername = u->asString();
        }
        out.assets.push_back(std::move(a));
    }
    return true;
}

} // namespace rhythia3ds
