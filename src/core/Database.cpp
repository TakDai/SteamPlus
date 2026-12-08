#include "core/Database.hpp"
#include "core/Logger.hpp"

#include <chrono>
#include <sstream>

namespace steamvault {

namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string colText(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    return txt ? reinterpret_cast<const char*>(txt) : "";
}

} // namespace

Database::~Database() {
    close();
}

bool Database::open(const std::string& dbPath) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
    if (sqlite3_open(dbPath.c_str(), &db_) != SQLITE_OK) {
        Logger::instance().error("Database", std::string("Erreur ouverture SQLite: ") + sqlite3_errmsg(db_));
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }
    exec("PRAGMA journal_mode=WAL;");
    exec("PRAGMA synchronous=NORMAL;");
    return initSchema();
}

void Database::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool Database::exec(const std::string& sql) {
    char* errMsg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        Logger::instance().error("Database", std::string("Erreur SQL: ") + (errMsg ? errMsg : "inconnue"));
        if (errMsg) sqlite3_free(errMsg);
        return false;
    }
    return true;
}

bool Database::initSchema() {
    const char* schema = R"SQL(
        CREATE TABLE IF NOT EXISTS owned_games (
            app_id INTEGER PRIMARY KEY,
            name TEXT NOT NULL,
            playtime_forever_min INTEGER DEFAULT 0,
            playtime_2weeks_min INTEGER DEFAULT 0,
            last_played_ts INTEGER DEFAULT 0,
            developer TEXT DEFAULT '',
            publisher TEXT DEFAULT '',
            genres TEXT DEFAULT '',
            categories TEXT DEFAULT '',
            price_eur REAL DEFAULT 0.0,
            metacritic INTEGER DEFAULT 0,
            release_year INTEGER DEFAULT 0,
            is_free INTEGER DEFAULT 0,
            has_trading_cards INTEGER DEFAULT 0,
            ach_unlocked INTEGER DEFAULT 0,
            ach_total INTEGER DEFAULT 0,
            details_fetched INTEGER DEFAULT 0,
            is_demo INTEGER DEFAULT 0,
            is_hidden INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS free_packages (
            sub_id INTEGER PRIMARY KEY,
            app_id INTEGER DEFAULT 0,
            name TEXT NOT NULL,
            package_type TEXT DEFAULT 'Game',
            source TEXT DEFAULT 'SteamStore',
            status INTEGER DEFAULT 0,
            last_message TEXT DEFAULT '',
            discovered_at INTEGER DEFAULT 0,
            claimed_at INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS giveaways (
            id TEXT PRIMARY KEY,
            title TEXT NOT NULL,
            description TEXT DEFAULT '',
            url TEXT DEFAULT '',
            source TEXT DEFAULT '',
            platform TEXT DEFAULT 'Steam',
            category INTEGER DEFAULT 2,
            steam_app_id INTEGER DEFAULT 0,
            worth TEXT DEFAULT '',
            end_date TEXT DEFAULT '',
            key_code TEXT DEFAULT '',
            discovered_at INTEGER DEFAULT 0,
            claimed INTEGER DEFAULT 0,
            bookmarked INTEGER DEFAULT 0,
            hidden INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS key_history (
            key_code TEXT PRIMARY KEY,
            label TEXT DEFAULT '',
            source TEXT DEFAULT '',
            status INTEGER DEFAULT 0,
            response_message TEXT DEFAULT '',
            timestamp INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS card_queue (
            app_id INTEGER PRIMARY KEY,
            game_name TEXT NOT NULL,
            cards_remaining INTEGER DEFAULT 0,
            cards_total INTEGER DEFAULT 0,
            playtime_hours REAL DEFAULT 0.0,
            est_value_eur REAL DEFAULT 0.05,
            blacklisted INTEGER DEFAULT 0
        );

        CREATE TABLE IF NOT EXISTS wishlist_deals (
            app_id INTEGER PRIMARY KEY,
            title TEXT NOT NULL,
            normal_price REAL DEFAULT 0.0,
            sale_price REAL DEFAULT 0.0,
            historical_low REAL DEFAULT 0.0,
            savings_pct INTEGER DEFAULT 0,
            steam_rating INTEGER DEFAULT 0,
            metacritic INTEGER DEFAULT 0,
            deal_rating TEXT DEFAULT '',
            source TEXT DEFAULT 'SteamWishlist',
            is_free_100 INTEGER DEFAULT 0,
            is_hist_low INTEGER DEFAULT 0,
            updated_at INTEGER DEFAULT 0
        );
    )SQL";
    bool ok = exec(schema);
    // Silent migrations for existing pre-v0.8 databases
    sqlite3_exec(db_, "ALTER TABLE owned_games ADD COLUMN is_demo INTEGER DEFAULT 0;", nullptr, nullptr, nullptr);
    sqlite3_exec(db_, "ALTER TABLE owned_games ADD COLUMN is_hidden INTEGER DEFAULT 0;", nullptr, nullptr, nullptr);
    return ok;
}

std::string Database::joinStrings(const std::vector<std::string>& vec) {
    std::ostringstream oss;
    for (size_t i = 0; i < vec.size(); ++i) {
        if (i > 0) oss << "|";
        oss << vec[i];
    }
    return oss.str();
}

std::vector<std::string> Database::splitStrings(const std::string& str) {
    std::vector<std::string> out;
    if (str.empty()) return out;
    std::istringstream iss(str);
    std::string token;
    while (std::getline(iss, token, '|')) {
        if (!token.empty()) out.push_back(token);
    }
    return out;
}

bool Database::upsertOwnedGame(const OwnedGame& g) {
    return upsertOwnedGames({g});
}

bool Database::upsertOwnedGames(const std::vector<OwnedGame>& games) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    exec("BEGIN TRANSACTION;");
    const char* sql = R"SQL(
        INSERT INTO owned_games (
            app_id, name, playtime_forever_min, playtime_2weeks_min, last_played_ts,
            developer, publisher, genres, categories, price_eur, metacritic,
            release_year, is_free, has_trading_cards, ach_unlocked, ach_total, details_fetched,
            is_demo, is_hidden
        ) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19)
        ON CONFLICT(app_id) DO UPDATE SET
            name = excluded.name,
            playtime_forever_min = MAX(owned_games.playtime_forever_min, excluded.playtime_forever_min),
            playtime_2weeks_min = MAX(owned_games.playtime_2weeks_min, excluded.playtime_2weeks_min),
            last_played_ts = MAX(owned_games.last_played_ts, excluded.last_played_ts),
            developer = CASE WHEN excluded.details_fetched = 1 THEN excluded.developer ELSE owned_games.developer END,
            publisher = CASE WHEN excluded.details_fetched = 1 THEN excluded.publisher ELSE owned_games.publisher END,
            genres = CASE WHEN excluded.details_fetched = 1 THEN excluded.genres ELSE owned_games.genres END,
            categories = CASE WHEN excluded.details_fetched = 1 THEN excluded.categories ELSE owned_games.categories END,
            price_eur = CASE WHEN excluded.details_fetched = 1 THEN excluded.price_eur ELSE owned_games.price_eur END,
            metacritic = CASE WHEN excluded.details_fetched = 1 THEN excluded.metacritic ELSE owned_games.metacritic END,
            release_year = CASE WHEN excluded.details_fetched = 1 THEN excluded.release_year ELSE owned_games.release_year END,
            is_free = CASE WHEN excluded.details_fetched = 1 THEN excluded.is_free ELSE owned_games.is_free END,
            has_trading_cards = CASE WHEN excluded.details_fetched = 1 THEN excluded.has_trading_cards ELSE owned_games.has_trading_cards END,
            ach_unlocked = CASE WHEN excluded.ach_total > 0 THEN excluded.ach_unlocked ELSE owned_games.ach_unlocked END,
            ach_total = CASE WHEN excluded.ach_total > 0 THEN excluded.ach_total ELSE owned_games.ach_total END,
            details_fetched = MAX(owned_games.details_fetched, excluded.details_fetched),
            is_demo = MAX(owned_games.is_demo, excluded.is_demo),
            is_hidden = MAX(owned_games.is_hidden, excluded.is_hidden);
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        exec("ROLLBACK;");
        return false;
    }

    for (const auto& g : games) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 1, g.appId);
        sqlite3_bind_text(stmt, 2, g.name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, g.playtimeForeverMin);
        sqlite3_bind_int(stmt, 4, g.playtime2WeeksMin);
        sqlite3_bind_int64(stmt, 5, g.lastPlayedTimestamp);
        sqlite3_bind_text(stmt, 6, g.developer.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 7, g.publisher.c_str(), -1, SQLITE_TRANSIENT);
        std::string genresStr = joinStrings(g.genres);
        std::string catsStr = joinStrings(g.categories);
        sqlite3_bind_text(stmt, 8, genresStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 9, catsStr.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 10, g.priceEur);
        sqlite3_bind_int(stmt, 11, g.metacriticScore);
        sqlite3_bind_int(stmt, 12, g.releaseYear);
        sqlite3_bind_int(stmt, 13, g.isFree ? 1 : 0);
        sqlite3_bind_int(stmt, 14, g.hasTradingCards ? 1 : 0);
        sqlite3_bind_int(stmt, 15, g.achievementsUnlocked);
        sqlite3_bind_int(stmt, 16, g.achievementsTotal);
        sqlite3_bind_int(stmt, 17, g.detailsFetched ? 1 : 0);
        sqlite3_bind_int(stmt, 18, g.isDemo ? 1 : 0);
        sqlite3_bind_int(stmt, 19, g.isHidden ? 1 : 0);
        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    exec("COMMIT;");
    return true;
}

bool Database::updateOwnedGameFlags(uint32_t appId, bool isDemo, bool isHidden) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char* sql = "UPDATE owned_games SET is_demo = ?1, is_hidden = ?2 WHERE app_id = ?3;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, isDemo ? 1 : 0);
    sqlite3_bind_int(stmt, 2, isHidden ? 1 : 0);
    sqlite3_bind_int64(stmt, 3, appId);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<OwnedGame> Database::getOwnedGames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<OwnedGame> out;
    if (!db_) return out;

    const char* sql = "SELECT app_id, name, playtime_forever_min, playtime_2weeks_min, last_played_ts, "
                      "developer, publisher, genres, categories, price_eur, metacritic, release_year, "
                      "is_free, has_trading_cards, ach_unlocked, ach_total, details_fetched, "
                      "is_demo, is_hidden "
                      "FROM owned_games ORDER BY playtime_forever_min DESC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        OwnedGame g;
        g.appId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 0));
        g.name = colText(stmt, 1);
        g.playtimeForeverMin = sqlite3_column_int(stmt, 2);
        g.playtime2WeeksMin = sqlite3_column_int(stmt, 3);
        g.lastPlayedTimestamp = sqlite3_column_int64(stmt, 4);
        g.developer = colText(stmt, 5);
        g.publisher = colText(stmt, 6);
        g.genres = splitStrings(colText(stmt, 7));
        g.categories = splitStrings(colText(stmt, 8));
        g.priceEur = sqlite3_column_double(stmt, 9);
        g.metacriticScore = sqlite3_column_int(stmt, 10);
        g.releaseYear = sqlite3_column_int(stmt, 11);
        g.isFree = sqlite3_column_int(stmt, 12) != 0;
        g.hasTradingCards = sqlite3_column_int(stmt, 13) != 0;
        g.achievementsUnlocked = sqlite3_column_int(stmt, 14);
        g.achievementsTotal = sqlite3_column_int(stmt, 15);
        g.detailsFetched = sqlite3_column_int(stmt, 16) != 0;
        g.isDemo = sqlite3_column_int(stmt, 17) != 0;
        g.isHidden = sqlite3_column_int(stmt, 18) != 0;
        out.push_back(std::move(g));
    }

    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsertFreePackages(const std::vector<FreePackage>& packages) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    exec("BEGIN TRANSACTION;");
    const char* sql = R"SQL(
        INSERT INTO free_packages (
            sub_id, app_id, name, package_type, source, status, last_message, discovered_at, claimed_at
        ) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9)
        ON CONFLICT(sub_id) DO UPDATE SET
            app_id = CASE WHEN excluded.app_id > 0 THEN excluded.app_id ELSE free_packages.app_id END,
            name = CASE WHEN length(excluded.name) > 0 THEN excluded.name ELSE free_packages.name END,
            package_type = excluded.package_type,
            source = excluded.source;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        exec("ROLLBACK;");
        return false;
    }

    int64_t now = nowUnix();
    for (const auto& p : packages) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 1, p.subId);
        sqlite3_bind_int64(stmt, 2, p.appId);
        sqlite3_bind_text(stmt, 3, p.name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, p.packageType.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, p.source.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 6, static_cast<int>(p.status));
        sqlite3_bind_text(stmt, 7, p.lastMessage.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 8, p.discoveredAt > 0 ? p.discoveredAt : now);
        sqlite3_bind_int64(stmt, 9, p.claimedAt);
        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    exec("COMMIT;");
    return true;
}

bool Database::updateFreePackageStatus(uint32_t subId, PackageStatus status, const std::string& message, int64_t claimedAt) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char* sql = "UPDATE free_packages SET status = ?1, last_message = ?2, claimed_at = ?3 WHERE sub_id = ?4;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_int(stmt, 1, static_cast<int>(status));
    sqlite3_bind_text(stmt, 2, message.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, claimedAt);
    sqlite3_bind_int64(stmt, 4, subId);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<FreePackage> Database::getFreePackages() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<FreePackage> out;
    if (!db_) return out;

    const char* sql = "SELECT sub_id, app_id, name, package_type, source, status, last_message, discovered_at, claimed_at "
                      "FROM free_packages ORDER BY status ASC, discovered_at DESC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        FreePackage p;
        p.subId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 0));
        p.appId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 1));
        p.name = colText(stmt, 2);
        p.packageType = colText(stmt, 3);
        p.source = colText(stmt, 4);
        p.status = static_cast<PackageStatus>(sqlite3_column_int(stmt, 5));
        p.lastMessage = colText(stmt, 6);
        p.discoveredAt = sqlite3_column_int64(stmt, 7);
        p.claimedAt = sqlite3_column_int64(stmt, 8);
        out.push_back(std::move(p));
    }

    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsertGiveaways(const std::vector<GiveawayItem>& items) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    exec("BEGIN TRANSACTION;");
    const char* sql = R"SQL(
        INSERT INTO giveaways (
            id, title, description, url, source, platform, category,
            steam_app_id, worth, end_date, key_code, discovered_at, claimed, bookmarked, hidden
        ) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15)
        ON CONFLICT(id) DO UPDATE SET
            title = excluded.title,
            description = excluded.description,
            url = excluded.url,
            worth = excluded.worth,
            end_date = excluded.end_date,
            key_code = CASE WHEN length(excluded.key_code) > 0 THEN excluded.key_code ELSE giveaways.key_code END;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        exec("ROLLBACK;");
        return false;
    }

    int64_t now = nowUnix();
    for (const auto& g : items) {
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt, 1, g.id.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, g.title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, g.description.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, g.url.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, g.source.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, g.platform.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 7, static_cast<int>(g.category));
        sqlite3_bind_int64(stmt, 8, g.steamAppId);
        sqlite3_bind_text(stmt, 9, g.worth.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 10, g.endDate.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 11, g.keyCode.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 12, g.discoveredAt > 0 ? g.discoveredAt : now);
        sqlite3_bind_int(stmt, 13, g.claimed ? 1 : 0);
        sqlite3_bind_int(stmt, 14, g.bookmarked ? 1 : 0);
        sqlite3_bind_int(stmt, 15, g.hidden ? 1 : 0);
        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    exec("COMMIT;");
    return true;
}

bool Database::updateGiveawayFlags(const std::string& id, bool claimed, bool bookmarked, bool hidden) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char* sql = "UPDATE giveaways SET claimed = ?1, bookmarked = ?2, hidden = ?3 WHERE id = ?4;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_int(stmt, 1, claimed ? 1 : 0);
    sqlite3_bind_int(stmt, 2, bookmarked ? 1 : 0);
    sqlite3_bind_int(stmt, 3, hidden ? 1 : 0);
    sqlite3_bind_text(stmt, 4, id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<GiveawayItem> Database::getGiveaways(bool includeHidden) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<GiveawayItem> out;
    if (!db_) return out;

    std::string sql = "SELECT id, title, description, url, source, platform, category, steam_app_id, "
                      "worth, end_date, key_code, discovered_at, claimed, bookmarked, hidden FROM giveaways ";
    if (!includeHidden) {
        sql += "WHERE hidden = 0 ";
    }
    sql += "ORDER BY bookmarked DESC, discovered_at DESC;";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        GiveawayItem g;
        g.id = colText(stmt, 0);
        g.title = colText(stmt, 1);
        g.description = colText(stmt, 2);
        g.url = colText(stmt, 3);
        g.source = colText(stmt, 4);
        g.platform = colText(stmt, 5);
        g.category = static_cast<GiveawayCategory>(sqlite3_column_int(stmt, 6));
        g.steamAppId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 7));
        g.worth = colText(stmt, 8);
        g.endDate = colText(stmt, 9);
        g.keyCode = colText(stmt, 10);
        g.discoveredAt = sqlite3_column_int64(stmt, 11);
        g.claimed = sqlite3_column_int(stmt, 12) != 0;
        g.bookmarked = sqlite3_column_int(stmt, 13) != 0;
        g.hidden = sqlite3_column_int(stmt, 14) != 0;
        out.push_back(std::move(g));
    }

    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsertKeyEntry(const SteamKeyEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char* sql = R"SQL(
        INSERT INTO key_history (key_code, label, source, status, response_message, timestamp)
        VALUES (?1, ?2, ?3, ?4, ?5, ?6)
        ON CONFLICT(key_code) DO UPDATE SET
            label = CASE WHEN length(excluded.label) > 0 THEN excluded.label ELSE key_history.label END,
            status = excluded.status,
            response_message = excluded.response_message,
            timestamp = excluded.timestamp;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, entry.key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, entry.label.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, entry.source.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, static_cast<int>(entry.status));
    sqlite3_bind_text(stmt, 5, entry.responseMessage.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 6, entry.timestamp > 0 ? entry.timestamp : nowUnix());
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<SteamKeyEntry> Database::getKeyHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<SteamKeyEntry> out;
    if (!db_) return out;

    const char* sql = "SELECT key_code, label, source, status, response_message, timestamp "
                      "FROM key_history ORDER BY timestamp DESC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        SteamKeyEntry e;
        e.key = colText(stmt, 0);
        e.label = colText(stmt, 1);
        e.source = colText(stmt, 2);
        e.status = static_cast<KeyRedeemStatus>(sqlite3_column_int(stmt, 3));
        e.responseMessage = colText(stmt, 4);
        e.timestamp = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(e));
    }

    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsertCardDrops(const std::vector<CardDropItem>& items) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    exec("BEGIN TRANSACTION;");
    const char* sql = R"SQL(
        INSERT INTO card_queue (app_id, game_name, cards_remaining, cards_total, playtime_hours, est_value_eur, blacklisted)
        VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)
        ON CONFLICT(app_id) DO UPDATE SET
            game_name = excluded.game_name,
            cards_remaining = excluded.cards_remaining,
            cards_total = MAX(card_queue.cards_total, excluded.cards_total),
            playtime_hours = excluded.playtime_hours,
            est_value_eur = excluded.est_value_eur;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        exec("ROLLBACK;");
        return false;
    }

    for (const auto& c : items) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 1, c.appId);
        sqlite3_bind_text(stmt, 2, c.gameName.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, c.cardsRemaining);
        sqlite3_bind_int(stmt, 4, c.cardsTotal);
        sqlite3_bind_double(stmt, 5, c.playtimeHours);
        sqlite3_bind_double(stmt, 6, c.estimatedCardValueEur);
        sqlite3_bind_int(stmt, 7, c.blacklisted ? 1 : 0);
        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    exec("COMMIT;");
    return true;
}

bool Database::updateCardBlacklist(uint32_t appId, bool blacklisted) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const char* sql = "UPDATE card_queue SET blacklisted = ?1 WHERE app_id = ?2;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_int(stmt, 1, blacklisted ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, appId);
    bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

std::vector<CardDropItem> Database::getCardDrops() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<CardDropItem> out;
    if (!db_) return out;

    const char* sql = "SELECT app_id, game_name, cards_remaining, cards_total, playtime_hours, est_value_eur, blacklisted "
                      "FROM card_queue ORDER BY blacklisted ASC, cards_remaining DESC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        CardDropItem c;
        c.appId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 0));
        c.gameName = colText(stmt, 1);
        c.cardsRemaining = sqlite3_column_int(stmt, 2);
        c.cardsTotal = sqlite3_column_int(stmt, 3);
        c.playtimeHours = sqlite3_column_double(stmt, 4);
        c.estimatedCardValueEur = sqlite3_column_double(stmt, 5);
        c.blacklisted = sqlite3_column_int(stmt, 6) != 0;
        out.push_back(std::move(c));
    }

    sqlite3_finalize(stmt);
    return out;
}

bool Database::upsertWishlistDeals(const std::vector<WishlistDealItem>& items) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    exec("BEGIN TRANSACTION;");
    const char* sql = R"SQL(
        INSERT INTO wishlist_deals (
            app_id, title, normal_price, sale_price, historical_low,
            savings_pct, steam_rating, metacritic, deal_rating, source,
            is_free_100, is_hist_low, updated_at
        ) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13)
        ON CONFLICT(app_id) DO UPDATE SET
            title = excluded.title,
            normal_price = excluded.normal_price,
            sale_price = excluded.sale_price,
            historical_low = CASE WHEN excluded.historical_low > 0 THEN excluded.historical_low ELSE wishlist_deals.historical_low END,
            savings_pct = excluded.savings_pct,
            steam_rating = CASE WHEN excluded.steam_rating > 0 THEN excluded.steam_rating ELSE wishlist_deals.steam_rating END,
            metacritic = CASE WHEN excluded.metacritic > 0 THEN excluded.metacritic ELSE wishlist_deals.metacritic END,
            deal_rating = excluded.deal_rating,
            source = excluded.source,
            is_free_100 = excluded.is_free_100,
            is_hist_low = excluded.is_hist_low,
            updated_at = excluded.updated_at;
    )SQL";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        exec("ROLLBACK;");
        return false;
    }

    int64_t now = nowUnix();
    for (const auto& d : items) {
        sqlite3_reset(stmt);
        sqlite3_bind_int64(stmt, 1, d.appId);
        sqlite3_bind_text(stmt, 2, d.title.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 3, d.normalPriceEur);
        sqlite3_bind_double(stmt, 4, d.salePriceEur);
        sqlite3_bind_double(stmt, 5, d.historicalLowEur);
        sqlite3_bind_int(stmt, 6, d.savingsPercent);
        sqlite3_bind_int(stmt, 7, d.steamRatingPercent);
        sqlite3_bind_int(stmt, 8, d.metacriticScore);
        sqlite3_bind_text(stmt, 9, d.dealRating.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 10, d.source.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 11, d.isFree100Off ? 1 : 0);
        sqlite3_bind_int(stmt, 12, d.isHistoricalLow ? 1 : 0);
        sqlite3_bind_int64(stmt, 13, d.updatedAt > 0 ? d.updatedAt : now);
        sqlite3_step(stmt);
    }

    sqlite3_finalize(stmt);
    exec("COMMIT;");
    return true;
}

std::vector<WishlistDealItem> Database::getWishlistDeals() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WishlistDealItem> out;
    if (!db_) return out;

    const char* sql = "SELECT app_id, title, normal_price, sale_price, historical_low, savings_pct, "
                      "steam_rating, metacritic, deal_rating, source, is_free_100, is_hist_low, updated_at "
                      "FROM wishlist_deals ORDER BY is_free_100 DESC, savings_pct DESC, deal_rating DESC;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return out;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        WishlistDealItem d;
        d.appId = static_cast<uint32_t>(sqlite3_column_int64(stmt, 0));
        d.title = colText(stmt, 1);
        d.normalPriceEur = sqlite3_column_double(stmt, 2);
        d.salePriceEur = sqlite3_column_double(stmt, 3);
        d.historicalLowEur = sqlite3_column_double(stmt, 4);
        d.savingsPercent = sqlite3_column_int(stmt, 5);
        d.steamRatingPercent = sqlite3_column_int(stmt, 6);
        d.metacriticScore = sqlite3_column_int(stmt, 7);
        d.dealRating = colText(stmt, 8);
        d.source = colText(stmt, 9);
        d.isFree100Off = sqlite3_column_int(stmt, 10) != 0;
        d.isHistoricalLow = sqlite3_column_int(stmt, 11) != 0;
        d.updatedAt = sqlite3_column_int64(stmt, 12);
        out.push_back(std::move(d));
    }

    sqlite3_finalize(stmt);
    return out;
}

void Database::populateDemoData() {
    int64_t now = nowUnix();

    std::vector<OwnedGame> demoGames = {
        {730, "Counter-Strike 2", 42800, 320, now - 86400, "Valve", "Valve", {"Action", "FPS"}, {"Multi-player", "Steam Trading Cards"}, 0.0, 83, 2012, true, true, 1, 1, true},
        {1091500, "Cyberpunk 2077", 8420, 180, now - 172800, "CD PROJEKT RED", "CD PROJEKT RED", {"RPG", "Action"}, {"Single-player", "Steam Trading Cards"}, 59.99, 86, 2020, false, true, 48, 57, true},
        {1245620, "ELDEN RING", 11200, 0, now - 2500000, "FromSoftware", "Bandai Namco", {"RPG", "Action"}, {"Single-player", "Co-op", "Steam Trading Cards"}, 59.99, 94, 2022, false, true, 42, 42, true},
        {413150, "Stardew Valley", 6950, 90, now - 400000, "ConcernedApe", "ConcernedApe", {"Indie", "RPG", "Simulation"}, {"Single-player", "Co-op", "Steam Trading Cards"}, 13.99, 89, 2016, false, true, 34, 49, true},
        {367520, "Hollow Knight", 3210, 0, now - 5000000, "Team Cherry", "Team Cherry", {"Indie", "Action", "Adventure"}, {"Single-player", "Steam Trading Cards"}, 14.79, 87, 2017, false, true, 51, 63, true},
        {1145360, "Hades", 4580, 0, now - 1200000, "Supergiant Games", "Supergiant Games", {"Indie", "Action", "RPG"}, {"Single-player", "Steam Trading Cards"}, 24.50, 93, 2020, false, true, 49, 49, true},
        {620, "Portal 2", 1420, 0, now - 9000000, "Valve", "Valve", {"Action", "Adventure"}, {"Single-player", "Co-op", "Steam Trading Cards"}, 9.75, 95, 2011, false, true, 38, 51, true},
        {548430, "Deep Rock Galactic", 5100, 240, now - 43200, "Ghost Ship Games", "Coffee Stain", {"Action", "FPS", "Co-op"}, {"Co-op", "Multi-player", "Steam Trading Cards"}, 29.99, 85, 2020, false, true, 45, 69, true},
        {292030, "The Witcher 3: Wild Hunt", 7850, 0, now - 7000000, "CD PROJEKT RED", "CD PROJEKT RED", {"RPG"}, {"Single-player", "Steam Trading Cards"}, 29.99, 93, 2015, false, true, 64, 78, true},
        {427520, "Factorio", 9600, 120, now - 300000, "Wube Software", "Wube Software", {"Indie", "Simulation", "Strategy"}, {"Single-player", "Multi-player"}, 32.00, 90, 2020, false, false, 29, 38, true},
        {1794680, "Vampire Survivors", 2340, 0, now - 1500000, "poncle", "poncle", {"Indie", "Action", "Casual"}, {"Single-player", "Steam Trading Cards"}, 4.99, 86, 2022, false, true, 180, 220, true},
        {1086940, "Baldur's Gate 3", 10450, 410, now - 10800, "Larian Studios", "Larian Studios", {"RPG", "Adventure", "Strategy"}, {"Single-player", "Co-op", "Steam Trading Cards"}, 59.99, 96, 2023, false, true, 39, 54, true},
        {2379780, "Balatro", 2890, 360, now - 21600, "LocalThunk", "Playstack", {"Indie", "Strategy", "Casual"}, {"Single-player", "Steam Trading Cards"}, 13.99, 90, 2024, false, true, 22, 31, true},
        {814380, "Sekiro: Shadows Die Twice", 0, 0, 0, "FromSoftware", "Activision", {"Action", "Adventure"}, {"Single-player", "Steam Trading Cards"}, 59.99, 88, 2019, false, true, 0, 34, true},
        {264710, "Subnautica", 0, 0, 0, "Unknown Worlds", "Unknown Worlds", {"Indie", "Adventure", "Survival"}, {"Single-player", "Steam Trading Cards"}, 29.99, 87, 2018, false, true, 0, 17, true},
        {1174180, "Red Dead Redemption 2", 85, 0, now - 8000000, "Rockstar Games", "Rockstar Games", {"Action", "Adventure"}, {"Single-player", "Multi-player"}, 59.99, 93, 2019, false, false, 3, 51, true},
        {250900, "The Binding of Isaac: Rebirth", 0, 0, 0, "Nicalis", "Nicalis", {"Indie", "Action"}, {"Single-player", "Steam Trading Cards"}, 14.99, 86, 2014, false, true, 0, 637, true},
        {391540, "Undertale", 0, 0, 0, "tobyfox", "tobyfox", {"Indie", "RPG"}, {"Single-player", "Steam Trading Cards"}, 9.99, 92, 2015, false, true, 0, 0, true},
        {440, "Team Fortress 2", 3120, 0, now - 12000000, "Valve", "Valve", {"Action", "FPS"}, {"Multi-player", "Steam Trading Cards"}, 0.0, 92, 2007, true, true, 240, 520, true, false, false},
        {570, "Dota 2", 45, 0, now - 15000000, "Valve", "Valve", {"Action", "Strategy"}, {"Multi-player", "Steam Trading Cards"}, 0.0, 90, 2013, true, true, 0, 0, true, false, false},
        {251570, "7 Days to Die", 640, 0, now - 3000000, "The Fun Pimps", "The Fun Pimps", {"Action", "Survival"}, {"Co-op", "Steam Trading Cards"}, 44.99, 73, 2024, false, true, 12, 43, true, false, false},
        {2231770, "Resident Evil 4 Chainsaw Demo", 25, 0, now - 4000000, "CAPCOM Co., Ltd.", "CAPCOM Co., Ltd.", {"Action"}, {"Single-player", "Game demo"}, 0.0, 0, 2023, true, false, 0, 0, true, true, false},
        {219, "Half-Life 2: Demo", 0, 0, 0, "Valve", "Valve", {"Action"}, {"Single-player", "Game demo"}, 0.0, 0, 2004, true, false, 0, 0, true, true, false},
        {3489700, "Stellar Blade Demo", 35, 0, now - 600000, "SHIFT UP", "PlayStation Publishing", {"Action", "RPG"}, {"Single-player", "Game demo"}, 0.0, 0, 2025, true, false, 0, 0, true, true, false}
    };
    upsertOwnedGames(demoGames);

    std::vector<FreePackage> demoPackages = {
        {17906, 230410, "Warframe", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {304930, 304930, "Unturned", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {555160, 1085660, "Destiny 2", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {291550, 291550, "Brawlhalla", "Game", "SteamDB", PackageStatus::Claimed, "Licence ajoutee", now - 7200, now - 1800},
        {238960, 238960, "Path of Exile", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {1172470, 1172470, "Apex Legends", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {1599340, 1599340, "Lost Ark", "Game", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {1623730, 1623730, "Palworld - Dedicated Server", "Tool", "SteamDB", PackageStatus::Pending, "", now - 3600, 0},
        {444200, 444200, "World of Tanks Blitz", "Game", "SteamStore", PackageStatus::AlreadyOwned, "Deja dans la bibliotheque", now - 7200, 0},
        {960090, 960090, "Bloons TD Battles 2", "Game", "SteamStore", PackageStatus::Pending, "", now - 1800, 0}
    };
    upsertFreePackages(demoPackages);

    std::vector<GiveawayItem> demoGiveaways = {
        {"demo_1", "[Steam] Indie Roguelite Alpha - Cle Dev Gratuite", "Acces anticipe / Playtest dev key disponible pour les 500 premiers testeurs.", "https://store.steampowered.com/", "r/FreeGameFindings", "Steam", GiveawayCategory::DevKeyBeta, 0, "14.99 EUR", "48h restantes", "", now - 1800, false, true, false},
        {"demo_2", "100% Off Steam: Classic Strategy Edition", "Offre promotionnelle Steam gratuite a vie jusqu'a demain 19h.", "https://store.steampowered.com/", "Steam100Off", "Steam", GiveawayCategory::FreeToKeep, 0, "19.99 EUR", "Demain 19:00", "", now - 3600, false, false, false},
        {"demo_3", "Closed Beta Key Drop - Sci-Fi Extraction Shooter", "Distribution officielle de cles beta Steam sur GamerPower.", "https://www.gamerpower.com/", "GamerPower", "Steam", GiveawayCategory::DevKeyBeta, 0, "Beta", "Stock limite", "", now - 5400, false, false, false},
        {"demo_4", "Free Soundtrack & Skin Pack DLC", "Pack DLC gratuit pour les possesseurs du jeu de base.", "https://www.gamerpower.com/", "GamerPower", "Steam", GiveawayCategory::DlcLoot, 0, "4.99 EUR", "7 jours", "", now - 7200, false, false, false}
    };
    upsertGiveaways(demoGiveaways);

    std::vector<CardDropItem> demoCards = {
        {814380, "Sekiro: Shadows Die Twice", 4, 7, 0.0, 0.09, false, false, 0},
        {264710, "Subnautica", 3, 6, 0.0, 0.07, false, false, 0},
        {250900, "The Binding of Isaac: Rebirth", 5, 9, 0.0, 0.06, false, false, 0},
        {391540, "Undertale", 3, 5, 0.0, 0.12, false, false, 0},
        {367520, "Hollow Knight", 2, 8, 53.5, 0.08, false, false, 0},
        {2379780, "Balatro", 3, 6, 48.1, 0.14, false, false, 0}
    };
    upsertCardDrops(demoCards);

    std::vector<WishlistDealItem> demoDeals = {
        {1145350, "Hades II", 28.99, 26.09, 26.09, 10, 94, 0, "9.2", "SteamWishlist", false, true, now},
        {524220, "NieR:Automata", 39.99, 15.99, 13.39, 60, 86, 84, "9.5", "SteamWishlist", false, false, now},
        {105600, "Terraria", 9.75, 4.87, 1.99, 50, 97, 83, "9.8", "CheapShark", false, false, now},
        {220, "Half-Life 2", 9.75, 0.97, 0.97, 90, 97, 96, "10.0", "CheapShark", false, true, now},
        {582010, "Monster Hunter: World", 29.99, 9.89, 9.89, 67, 88, 88, "9.6", "SteamWishlist", false, true, now}
    };
    upsertWishlistDeals(demoDeals);

    Logger::instance().success("Demo", "Donnees de demonstration chargees (20 jeux, 10 free packages, 4 giveaways, 6 cartes, 5 promos).");
}

} // namespace steamvault
