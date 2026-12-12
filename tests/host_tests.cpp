#include "../src/core/input.hpp"
#include "../src/core/judgment.hpp"
#include "../src/core/json.hpp"
#include "../src/core/parse_maps.hpp"
#include "../src/core/settings.hpp"
#include "../src/core/store_api.hpp"
#include "../src/core/zip.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace rhythia3ds;

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            ++g_pass;                                                          \
            std::printf("PASS %s\n", msg);                                     \
        } else {                                                               \
            ++g_fail;                                                          \
            std::printf("FAIL %s (line %d)\n", msg, __LINE__);                 \
        }                                                                      \
    } while (0)

static bool approx(double a, double b, double eps = 1e-6) { return std::fabs(a - b) <= eps; }

static std::vector<std::uint8_t> readFile(const char* path) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> data(static_cast<size_t>(len));
    if (len > 0) {
        size_t got = std::fread(data.data(), 1, data.size(), f);
        (void)got;
    }
    std::fclose(f);
    return data;
}

static void testJson() {
    JsonValue v;
    std::string err;
    CHECK(parseJson(R"({"a":[1,2.5,"xAé",true,null],"b":{"c":-3}})", v, &err), "json parse");
    const JsonValue* a = v.find("a");
    CHECK(a && a->array.size() == 5, "json array size");
    CHECK(a && a->array[2].str.size() == 4, "json unicode escape to utf8");
    CHECK(v.find("b") && v.find("b")->find("c") && v.find("b")->find("c")->asInt() == -3,
          "json nested int");
    JsonValue bad;
    CHECK(!parseJson("{oops", bad, &err), "json rejects garbage");
}

static void testJudgment() {
    AttemptStats st;
    st.init(1000, 1.0, 1.0);
    CHECK(st.comboMultiplierIncrement == 5, "multiplier increment max(2,1000/200)=5");
    Note n0{0, 1000, 0.0f, 0.0f};
    st.onHit(0, 1000.0, n0);
    CHECK(st.lastGain == 100, "perfect hit gain 100 at mult1 speed1");
    CHECK(st.hits == 1 && st.judged == 1 && approx(st.accuracy(), 100.0), "accuracy after 1 hit");
    Note n1{1, 2000, 0.0f, 0.0f};
    st.onHit(1, 2055.0, n1);
    CHECK(st.lastGain == 80, "55ms late gain 80 (factor 0.8)");
    st.onMiss(2);
    CHECK(st.judged == 3 && approx(st.accuracy(), 66.66), "accuracy 2/3 truncates to 66.66");
    CHECK(st.combo == 0 && st.comboMultiplier == 1, "miss resets combo and drops multiplier");

    AttemptStats st2;
    st2.init(40, 1.0, 1.0);
    CHECK(st2.comboMultiplierIncrement == 2, "multiplier increment floor 2");
    Note na{0, 0, 0.0f, 0.0f};
    st2.onHit(0, 0.0, na);
    st2.onHit(1, 0.0, na);
    CHECK(st2.comboMultiplier == 2, "multiplier rises after increment hits");

    AttemptStats st3;
    st3.init(10, 1.0, 1.0);
    st3.onMiss(0);
    CHECK(approx(st3.health, 85.0) && approx(st3.healthStep, 18.0), "health after first miss");
    st3.onHit(0, 0.0, na);
    CHECK(approx(st3.healthStep, 15.0), "health step recovers to floor 15");
    CHECK(approx(st3.health, 85.0 + 15.0 / 1.75, 1e-9), "health gain on hit");

    Note cell{0, 0, 1.0f, -1.0f};
    CHECK(cursorHitsNote(1.0f, -1.0f, cell), "cursor in cell hits");
    CHECK(cursorHitsNote(0.45f, -1.0f, cell), "cursor within expanded cell hits");
    CHECK(!cursorHitsNote(0.4f, -1.0f, cell), "cursor outside expanded cell misses");
    CHECK(isPastHitWindow(1000, 1056.0, 1.0), "past window at +56ms speed1");
    CHECK(!isPastHitWindow(1000, 1055.0, 1.0), "not past window at +55ms speed1");
    CHECK(isPastHitWindow(1000, 1111.0, 2.0), "past window scales with speed");
}

static void testInput() {
    CursorMapper mapper;
    mapper.reset();
    mapper.touchBegan(160.0f, 120.0f, 320.0f, 240.0f);
    mapper.touchMoved(280.0f, 120.0f, 320.0f, 240.0f);
    Vec2f c = mapper.cursor();
    CHECK(approx(c.x, 0.5, 1e-5) && approx(c.y, 0.0, 1e-5), "relative drag 120px at sens .5 -> 0.5 world");
    mapper.touchMoved(280.0f, 0.0f, 320.0f, 240.0f);
    c = mapper.cursor();
    CHECK(approx(c.y, 0.5, 1e-5), "drag up moves cursor up");
    mapper.touchEnded();
    mapper.touchBegan(10.0f, 10.0f, 320.0f, 240.0f);
    c = mapper.cursor();
    CHECK(approx(c.x, 0.5, 1e-5) && approx(c.y, 0.5, 1e-5), "lift + retouch does not jump cursor");
    mapper.touchMoved(10000.0f, 120.0f, 320.0f, 240.0f);
    c = mapper.cursor();
    CHECK(approx(c.x, static_cast<float>(kBounds), 1e-4), "cursor clamps to bounds");

    CursorConfig absCfg;
    absCfg.absolute = true;
    CursorMapper absMapper(absCfg);
    absMapper.update(true, 160.0f, 120.0f, 320.0f, 240.0f);
    Vec2f ac = absMapper.cursor();
    CHECK(approx(ac.x, 0.0, 1e-5) && approx(ac.y, 0.0, 1e-5), "absolute center -> origin");
    absMapper.update(true, 320.0f, 0.0f, 320.0f, 240.0f);
    ac = absMapper.cursor();
    CHECK(approx(ac.x, static_cast<float>(kBounds), 1e-4), "absolute corner -> bounds x");
    CHECK(approx(ac.y, static_cast<float>(kBounds), 1e-4), "absolute top -> bounds y (up)");

    CursorConfig areaCfg;
    areaCfg.calibX0 = 0.25f;
    areaCfg.calibX1 = 0.75f;
    areaCfg.calibY0 = 0.25f;
    areaCfg.calibY1 = 0.75f;
    CursorMapper areaMapper(areaCfg);
    areaMapper.touchBegan(160.0f, 120.0f, 320.0f, 240.0f);
    areaMapper.touchMoved(280.0f, 120.0f, 320.0f, 240.0f);
    Vec2f rc = areaMapper.cursor();
    CHECK(approx(rc.x, 1.0, 1e-5), "relative drag in half-width tablet doubles speed");

    CursorConfig absAreaCfg = areaCfg;
    absAreaCfg.absolute = true;
    CursorMapper absAreaMapper(absAreaCfg);
    absAreaMapper.update(true, 160.0f, 120.0f, 320.0f, 240.0f);
    Vec2f pc = absAreaMapper.cursor();
    CHECK(approx(pc.x, 0.0, 1e-5) && approx(pc.y, 0.0, 1e-5), "tablet center -> play center");
    absAreaMapper.update(true, 240.0f, 120.0f, 320.0f, 240.0f);
    pc = absAreaMapper.cursor();
    CHECK(approx(pc.x, static_cast<float>(kBounds), 1e-4), "tablet right edge -> play bounds");
}

static void testSettings() {
    Settings s;
    CHECK(approx(s.approachTimeSeconds(), 0.5), "default approach time 15/30 = 0.5s");
    CHECK(approx(s.noteDistance(500.0, 1.0), 15.0, 1e-9), "note spawns 15 units out at 500ms");
    CHECK(approx(s.noteDistance(250.0, 1.0), 7.5, 1e-9), "note 7.5 units out at 250ms");
    CHECK(approx(s.noteDistance(0.0, 1.0), 0.0, 1e-9), "note at plane at hit time");
    CHECK(approx(s.noteDistance(-55.0, 1.0), -1.65, 1e-9), "pushback 1.65 units past plane at +55ms");
    CHECK(approx(s.sensitivity, 0.5) && approx(s.fov, 70.0), "default sensitivity/fov");
    CHECK(approx(s.tabletWidth, 0.9) && approx(s.tabletHeight, 0.7) &&
              approx(s.tabletCenterX, 0.5) && approx(s.tabletCenterY, 0.5),
          "default tablet area");
}

static void testStoreApi() {
    BeatmapQuery q;
    q.page = 2;
    q.textFilter = "christmas";
    std::string req = buildGetBeatmapsRequest(q);
    JsonValue v;
    CHECK(parseJson(req, v), "getBeatmaps request is valid JSON");
    CHECK(v.find("session") && v.find("page") && v.find("textFilter") && v.find("status") &&
              v.find("showExplicit"),
          "getBeatmaps request fields");
    CHECK(beatmapsEndpoint() == "https://production.rhythia.com/api/getBeatmaps", "beatmaps endpoint");

    const char* response = R"({"total":1269,"viewPerPage":50,"currentPage":1,"beatmaps":[{"id":21466,"title":"X","ownerUsername":"someone","difficulty":4,"length":57396,"beatmapFile":"https://static.rhythia.com/x.sspm","starRating":3.25,"ranked":true,"explicit":false,"mapHash":"ab","previewImage":{"small":"s.webp","medium":"m.webp","large":"l.webp"}}]})";
    BeatmapListPage page;
    std::string err;
    CHECK(parseBeatmapList(response, page, &err), "parse beatmap list response");
    CHECK(page.total == 1269 && page.beatmaps.size() == 1, "beatmap list totals");
    CHECK(page.beatmaps.size() == 1 && page.beatmaps[0].lengthMs == 57396 &&
              page.beatmaps[0].previewLarge == "l.webp" && page.beatmaps[0].ranked,
          "beatmap summary fields");

    const char* skinResponse =
        R"({"assets":[{"id":"u1","assetType":"rhs","name":"S","fileName":"s.rhs","url":"https://static.rhythia.com/skin-assets/1/u1.rhs","previewUrl":null,"sizeBytes":119577,"downloadCount":42,"owner":{"username":"maker"}}],"page":1,"itemsPerPage":24,"total":1070,"totalPages":45})";
    SkinAssetPage sp;
    CHECK(parseSkinAssetList(skinResponse, sp, &err), "parse skin asset response");
    CHECK(sp.total == 1070 && sp.assets.size() == 1 && sp.assets[0].sizeBytes == 119577 &&
              sp.assets[0].ownerUsername == "maker",
          "skin asset fields");
}

static void testSsMapV1AndPhxm() {
    MapData m;
    std::string err;
    CHECK(parseSsMapV1Text("ignored,0|2|1000,2|0|2000\n", "testmap", m, &err), "SSMapV1 parse");
    CHECK(m.notes.size() == 2 && approx(m.notes[0].x, 1.0) && approx(m.notes[0].y, 1.0) &&
              m.notes[1].millisecond == 2000,
          "SSMapV1 transform");

    std::string meta =
        R"({"ID":"x","Artist":"A","Title":"T","Rating":1.5,"Mappers":["M1"],"Difficulty":3,"DifficultyName":"Hard","Length":1234,"HasAudio":true,"HasCover":true,"HasVideo":false,"AudioExt":"ogg"})";
    MapData pm;
    CHECK(parsePhxmMetadataJson(meta, pm, &err), "PHXM metadata parse");
    CHECK(pm.title == "T" && pm.difficulty == 3 && pm.mappers.size() == 1, "PHXM metadata fields");

    std::vector<std::uint8_t> phxmo;
    auto put32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) phxmo.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
    };
    put32(12);
    put32(2);
    put32(610);
    phxmo.push_back(0);
    phxmo.push_back(1);
    phxmo.push_back(3);
    put32(1000);
    phxmo.push_back(1);
    float fx = -0.5f, fy = 0.25f;
    std::uint32_t bx = 0, by = 0;
    std::memcpy(&bx, &fx, 4);
    std::memcpy(&by, &fy, 4);
    put32(bx);
    put32(by);
    std::vector<Note> notes;
    CHECK(parsePhxmo(phxmo.data(), phxmo.size(), notes, &err), "PHXMO parse");
    CHECK(notes.size() == 2 && approx(notes[0].x, 0.0) && approx(notes[0].y, 2.0) &&
              approx(notes[1].x, -0.5) && approx(notes[1].y, 0.25),
          "PHXMO byte/float forms");
}

static void testSamples(const char* rhmPath, const char* sspmPath) {
    std::string err;
    if (rhmPath) {
        std::vector<std::uint8_t> bytes = readFile(rhmPath);
        CHECK(!bytes.empty(), "sample RHM readable");
        MapData m;
        CHECK(parseRhmBytes(bytes.data(), bytes.size(), m, &err), "sample RHM parses");
        if (!err.empty()) std::printf("  rhm error: %s\n", err.c_str());
        CHECK(m.notes.size() == 469, "sample RHM note count 469");
        CHECK(!m.notes.empty() && m.notes.front().millisecond == 610, "sample RHM first note 610ms");
        CHECK(m.notes.size() > 0 && m.notes.back().millisecond == 62978, "sample RHM last note 62978ms");
        bool inRange = true;
        bool monotonic = true;
        for (size_t i = 0; i < m.notes.size(); ++i) {
            if (m.notes[i].x < -1.25f || m.notes[i].x > 1.25f || m.notes[i].y < -1.25f ||
                m.notes[i].y > 1.25f) {
                inRange = false;
            }
            if (i && m.notes[i].millisecond < m.notes[i - 1].millisecond) monotonic = false;
        }
        CHECK(inRange, "sample RHM notes inside grid after transform");
        CHECK(monotonic, "sample RHM notes time-ordered");
        CHECK(m.audioExt == "ogg", "sample RHM audio sniffs as ogg");
        CHECK(m.cover.size() >= 2 && m.cover[0] == 0xFF && m.cover[1] == 0xD8,
              "sample RHM cover is JPEG");
        CHECK(m.difficulty == 4 && m.difficultyName == "Merry Christmas you disgusting farmer~",
              "sample RHM difficulty fields");
        MapData viaDispatch;
        CHECK(parseMapBytes(bytes.data(), bytes.size(), "sample.rhm", viaDispatch, &err) &&
                  viaDispatch.notes.size() == 469,
              "parseMapBytes dispatch RHM");
    }
    if (sspmPath) {
        std::vector<std::uint8_t> bytes = readFile(sspmPath);
        CHECK(!bytes.empty(), "sample SSPM readable");
        MapData m;
        CHECK(parseSspmBytes(bytes.data(), bytes.size(), m, &err), "sample SSPM parses");
        if (!err.empty()) std::printf("  sspm error: %s\n", err.c_str());
        CHECK(m.notes.size() == 343, "sample SSPM note count 343");
        CHECK(m.notes.size() > 0 && m.notes.back().millisecond == 57396, "sample SSPM last note 57396ms");
        CHECK(m.lengthMs == 57396, "sample SSPM header length 57396");
        CHECK(m.difficulty == 4, "sample SSPM difficulty 4");
        CHECK(m.audioExt == "mp3", "sample SSPM audio sniffs as mp3");
        CHECK(m.title.find("Merry Christmas") != std::string::npos, "sample SSPM title");
        CHECK(m.mappers.size() == 1 && m.mappers[0] == "FRX", "sample SSPM mapper");
        bool monotonic = true;
        for (size_t i = 1; i < m.notes.size(); ++i) {
            if (m.notes[i].millisecond < m.notes[i - 1].millisecond) monotonic = false;
        }
        CHECK(monotonic, "sample SSPM notes sorted");
    }
}

int main(int argc, char** argv) {
    testJson();
    testJudgment();
    testInput();
    testSettings();
    testStoreApi();
    testSsMapV1AndPhxm();
    testSamples(argc > 1 ? argv[1] : nullptr, argc > 2 ? argv[2] : nullptr);
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
