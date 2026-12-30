#pragma once
#include <Geode/Geode.hpp>
#include <array>
#include <map>
using namespace geode::prelude;

enum class Txt { Search, Loading, Error, NoResults, Creator, Verifier, Attempts, Date, Video, Showcase, NA, More, NotHere, Collection, GetSong, Getting, OpenLevel };

// GD bitmap fonts have no accented letters, so every string is plain ASCII
inline std::string tr(Txt t) {
    static std::array<std::array<char const*, 2>, 17> const table {{
        {"Search by name", "Buscar por nombre"}, {"Loading...", "Cargando..."},
        {"Could not load AREDL", "No se pudo cargar AREDL"}, {"No results", "Sin resultados"},
        {"Creator", "Creador"}, {"Verifier", "Verificador"}, {"Attempts", "Intentos"},
        {"Date", "Fecha"}, {"Verification", "Video"}, {"Showcase", "Showcase"},
        {"N/A", "N/D"}, {"more", "mas"}, {"Not available while playing", "No disponible mientras juegas"}, {"Collection", "Coleccion"},
        {"Get song", "Bajar cancion"}, {"Downloading...", "Bajando..."}, {"Open level", "Abrir nivel"}
    }};
    int i = Mod::get()->getSettingValue<std::string>("language") == "Spanish" ? 1 : 0;
    return table[static_cast<int>(t)][i];
}

struct Level {
    std::string uuid, name;
    int position = 0, levelID = 0;
    // Filled lazily from /levels/{uuid} and /creators
    bool detailed = false, creditsLoaded = false;
    std::string publisher, firstCreator, verifier, date, video;
    int creatorCount = 0;
};

inline std::string str(matjson::Value const& v, char const* key) {
    return v.contains(key) ? v[key].asString().unwrapOr("") : "";
}
inline std::string userName(matjson::Value const& v) {
    auto n = str(v, "global_name");
    return n.empty() ? str(v, "username") : n;
}

inline std::vector<Level> parseList(matjson::Value const& json) {
    std::vector<Level> out;
    if (!json.isArray()) return out;
    for (auto const& v : json) {
        Level l;
        l.uuid = str(v, "id");
        l.name = str(v, "name");
        l.position = v["position"].asInt().unwrapOr(0);
        l.levelID = v["level_id"].asInt().unwrapOr(0);
        if (!l.uuid.empty() && l.position > 0) out.push_back(std::move(l));
    }
    std::sort(out.begin(), out.end(), [](auto const& a, auto const& b) { return a.position < b.position; });
    return out;
}

inline void parseDetail(Level& l, matjson::Value const& v) {
    if (v.contains("publisher")) l.publisher = userName(v["publisher"]);
    if (v.contains("verifications") && v["verifications"].isArray()) {
        for (auto const& r : v["verifications"]) {
            l.video = str(r, "video_url");
            if (r.contains("submitted_by")) l.verifier = userName(r["submitted_by"]);
            auto when = str(r, "achieved_at");
            if (when.size() >= 10) l.date = when.substr(0, 10);
            break;
        }
    }
    l.detailed = true;
}

inline void parseCreators(Level& l, matjson::Value const& v) {
    if (!v.isArray()) return;
    l.creatorCount = 0;
    for (auto const& u : v) {
        auto n = userName(u);
        if (n.empty()) continue;
        if (!l.creatorCount++) l.firstCreator = n;
    }
    l.creditsLoaded = true;
}

// Same style as the vanilla game: publisher, plus "more" if others took part
inline std::string creditName(Level const& l) {
    auto name = l.publisher.empty() ? l.firstCreator : l.publisher;
    if (name.empty()) return tr(Txt::NA);
    bool others = l.creatorCount > 1 || (l.creatorCount == 1 &&
        utils::string::toLower(l.firstCreator) != utils::string::toLower(name));
    return others ? name + " + " + tr(Txt::More) : name;
}

// Manual data by level ID or exact name: attempts, showcase, font
inline std::string overrideValue(Level const& l, char const* key) {
    static auto* data = new matjson::Value(
        utils::file::readJson(Mod::get()->getResourcesDir() / "overrides.json").unwrapOr(matjson::Value::object())
    );
    for (auto const& id : {std::to_string(l.levelID), l.name})
        if (data->contains(id)) return str((*data)[id], key);
    return "";
}

inline std::string youtubeID(std::string const& url) {
    for (std::string mark : {"youtu.be/", "v=", "/shorts/", "/live/"}) {
        auto p = url.find(mark);
        if (p != std::string::npos && url.find("youtu") != std::string::npos) {
            auto id = url.substr(p + mark.size(), 11);
            if (id.size() == 11) return id;
        }
    }
    return "";
}
