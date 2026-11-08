#include "util/Strings.h"
#include "core/RunRepository.h"

#include "core/SettingsStore.h"
#include "log/MythicRunDetector.h"

#include <windows.h>

#include <cstring>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace bean::core {
namespace {

struct sqlite3;
struct sqlite3_stmt;

constexpr int SQLITE_OK = 0;
constexpr int SQLITE_ROW = 100;
constexpr int SQLITE_DONE = 101;
constexpr int SQLITE_NULL = 5;
constexpr int SQLITE_OPEN_READONLY = 0x00000001;
constexpr int SQLITE_OPEN_READWRITE = 0x00000002;
constexpr int SQLITE_OPEN_CREATE = 0x00000004;
const auto SQLITE_TRANSIENT = reinterpret_cast<void(*)(void*)>(static_cast<intptr_t>(-1));

using sqlite3_open_v2_fn = int(*)(const char*, sqlite3**, int, const char*);
using sqlite3_close_fn = int(*)(sqlite3*);
using sqlite3_exec_fn = int(*)(sqlite3*, const char*, int(*)(void*, int, char**, char**), void*, char**);
using sqlite3_free_fn = void(*)(void*);
using sqlite3_prepare_v2_fn = int(*)(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
using sqlite3_bind_text_fn = int(*)(sqlite3_stmt*, int, const char*, int, void(*)(void*));
using sqlite3_bind_null_fn = int(*)(sqlite3_stmt*, int);
using sqlite3_bind_int_fn = int(*)(sqlite3_stmt*, int, int);
using sqlite3_step_fn = int(*)(sqlite3_stmt*);
using sqlite3_reset_fn = int(*)(sqlite3_stmt*);
using sqlite3_clear_bindings_fn = int(*)(sqlite3_stmt*);
using sqlite3_finalize_fn = int(*)(sqlite3_stmt*);
using sqlite3_column_text_fn = const unsigned char*(*)(sqlite3_stmt*, int);
using sqlite3_column_int_fn = int(*)(sqlite3_stmt*, int);
using sqlite3_column_type_fn = int(*)(sqlite3_stmt*, int);

struct SqliteApi {
    HMODULE dll = nullptr;
    sqlite3_open_v2_fn open_v2 = nullptr;
    sqlite3_close_fn close = nullptr;
    sqlite3_exec_fn exec = nullptr;
    sqlite3_free_fn free_fn = nullptr;
    sqlite3_prepare_v2_fn prepare_v2 = nullptr;
    sqlite3_bind_text_fn bind_text = nullptr;
    sqlite3_bind_null_fn bind_null = nullptr;
    sqlite3_bind_int_fn bind_int = nullptr;
    sqlite3_step_fn step = nullptr;
    sqlite3_reset_fn reset = nullptr;
    sqlite3_clear_bindings_fn clear_bindings = nullptr;
    sqlite3_finalize_fn finalize = nullptr;
    sqlite3_column_text_fn column_text = nullptr;
    sqlite3_column_int_fn column_int = nullptr;
    sqlite3_column_type_fn column_type = nullptr;
};

bool LoadSqliteApi(SqliteApi& api, std::string& error)
{
    api.dll = LoadLibraryW(L"winsqlite3.dll");
    if (!api.dll) {
        error = "Unable to load winsqlite3.dll.";
        return false;
    }

    auto load = [&](auto& fn, const char* name) -> bool {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(GetProcAddress(api.dll, name));
        if (!fn) {
            error = std::string("Missing SQLite export: ") + name;
            return false;
        }
        return true;
    };

    return load(api.open_v2, "sqlite3_open_v2")
        && load(api.close, "sqlite3_close")
        && load(api.exec, "sqlite3_exec")
        && load(api.free_fn, "sqlite3_free")
        && load(api.prepare_v2, "sqlite3_prepare_v2")
        && load(api.bind_text, "sqlite3_bind_text")
        && load(api.bind_null, "sqlite3_bind_null")
        && load(api.bind_int, "sqlite3_bind_int")
        && load(api.step, "sqlite3_step")
        && load(api.reset, "sqlite3_reset")
        && load(api.clear_bindings, "sqlite3_clear_bindings")
        && load(api.finalize, "sqlite3_finalize")
        && load(api.column_text, "sqlite3_column_text")
        && load(api.column_int, "sqlite3_column_int")
        && load(api.column_type, "sqlite3_column_type");
}

SqliteApi& GetSqliteApi()
{
    static SqliteApi api = [] {
        SqliteApi result{}; std::string error;
        if (!LoadSqliteApi(result,error)) { if (result.dll) FreeLibrary(result.dll); return SqliteApi{}; }
        return result;
    }();
    return api;
}

bool EnsureSqliteLoaded(std::string& error)
{
    auto& api = GetSqliteApi();
    if (!api.dll || !api.open_v2) {
        error = "SQLite runtime not available (winsqlite3.dll).";
        return false;
    }
    return true;
}

std::string ToIsoUtc(std::chrono::system_clock::time_point tp)
{
    const auto tt = std::chrono::system_clock::to_time_t(tp);
    std::tm tm{};
    gmtime_s(&tm, &tt);
    std::ostringstream os;
    os << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return os.str();
}

std::optional<std::chrono::system_clock::time_point> FromIsoUtc(const char* text)
{
    if (!text || *text == '\0') {
        return std::nullopt;
    }
    std::tm tm{};
    std::istringstream is(text);
    is >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    if (is.fail()) {
        return std::nullopt;
    }
    const time_t t = _mkgmtime(&tm);
    if (t == -1) {
        return std::nullopt;
    }
    return std::chrono::system_clock::from_time_t(t);
}

bool ExecuteSql(sqlite3* db, const char* sql, std::string& error)
{
    auto& api = GetSqliteApi();
    char* message = nullptr;
    const int rc = api.exec(db, sql, nullptr, nullptr, &message);
    if (rc == SQLITE_OK) {
        return true;
    }
    error = message ? message : "sqlite3_exec failed";
    if (message) {
        api.free_fn(message);
    }
    return false;
}

void BindTextOrNull(sqlite3_stmt* stmt, int index, const std::optional<std::string>& value)
{
    auto& api = GetSqliteApi();
    if (value.has_value()) {
        api.bind_text(stmt, index, value->c_str(), -1, SQLITE_TRANSIENT);
    } else {
        api.bind_null(stmt, index);
    }
}

void BindIntOrNull(sqlite3_stmt* stmt, int index, const std::optional<int>& value)
{
    auto& api = GetSqliteApi();
    if (value.has_value()) {
        api.bind_int(stmt, index, *value);
    } else {
        api.bind_null(stmt, index);
    }
}

bool TableHasColumn(sqlite3* db, const char* tableName, const char* columnName, std::string& error)
{
    auto& api = GetSqliteApi();
    sqlite3_stmt* stmt = nullptr;
    const std::string sql = std::string("PRAGMA table_info(") + tableName + ");";
    if (api.prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK || !stmt) {
        error = std::string("Unable to inspect ") + tableName + " schema.";
        return false;
    }

    bool found = false;
    while (api.step(stmt) == SQLITE_ROW) {
        const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 1));
        if (text && _stricmp(text, columnName) == 0) {
            found = true;
            break;
        }
    }

    api.finalize(stmt);
    return found;
}

bool RunParticipantsHasColumn(sqlite3* db, const char* columnName, std::string& error)
{
    return TableHasColumn(db, "run_participants", columnName, error);
}

bool GetSqliteUserVersion(sqlite3* db, int& version, std::string& error)
{
    auto& api = GetSqliteApi();
    sqlite3_stmt* stmt = nullptr;
    if (api.prepare_v2(db, "PRAGMA user_version;", -1, &stmt, nullptr) != SQLITE_OK || !stmt) {
        error = "Unable to read database user_version.";
        return false;
    }
    version = 0;
    if (api.step(stmt) == SQLITE_ROW) {
        version = api.column_int(stmt, 0);
    }
    api.finalize(stmt);
    return true;
}

bool SetSqliteUserVersion(sqlite3* db, int version, std::string& error)
{
    return ExecuteSql(db, ("PRAGMA user_version = " + std::to_string(version) + ";").c_str(), error);
}

// Current schema revision. Bump when adding numbered migrations below.
constexpr int kRunsDbUserVersion = 5;

bool MigrateRunParticipantsSchema(sqlite3* db, std::string& error)
{
    bool hasSpecName = false;
    bool hasClassName = false;
    if (!(hasSpecName = RunParticipantsHasColumn(db, "spec_name", error)) && !error.empty()) {
        return false;
    }
    if (!(hasClassName = RunParticipantsHasColumn(db, "class_name", error)) && !error.empty()) {
        return false;
    }

    if (!hasSpecName && !hasClassName) {
        return true;
    }

    if (!ExecuteSql(db, "BEGIN IMMEDIATE TRANSACTION;", error)) {
        return false;
    }

    const char* migrateSql =
        "ALTER TABLE run_participants RENAME TO run_participants_old;"
        "CREATE TABLE run_participants ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "run_id INTEGER NOT NULL,"
        "unit_guid TEXT NOT NULL,"
        "player_name TEXT,"
        "realm TEXT,"
        "region TEXT,"
        "spec_id INTEGER,"
        "FOREIGN KEY(run_id) REFERENCES runs(id) ON DELETE CASCADE"
        ");"
        "INSERT INTO run_participants (id, run_id, unit_guid, player_name, realm, region, spec_id) "
        "SELECT id, run_id, unit_guid, player_name, realm, region, spec_id FROM run_participants_old;"
        "DROP TABLE run_participants_old;"
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_run_participants_run_guid ON run_participants(run_id, unit_guid);";

    if (!ExecuteSql(db, migrateSql, error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    if (!ExecuteSql(db, "COMMIT;", error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    return true;
}

bool MigrateAddEncoderPresetColumn(sqlite3* db, std::string& error)
{
    error.clear();
    bool hasColumn = false;
    if (!(hasColumn = TableHasColumn(db, "runs", "encoder_preset", error)) && !error.empty()) {
        return false;
    }
    if (hasColumn) {
        return true;
    }
    return ExecuteSql(db, "ALTER TABLE runs ADD COLUMN encoder_preset TEXT;", error);
}

bool MigrateRecordingIdentity(sqlite3* db, std::string& error)
{
    bool hasContentHash = false;
    if (!(hasContentHash = TableHasColumn(db, "runs", "content_hash", error)) && !error.empty()) {
        return false;
    }

    if (!ExecuteSql(db, "BEGIN IMMEDIATE TRANSACTION;", error)) {
        return false;
    }
    const char* migrationSql =
        "CREATE TABLE IF NOT EXISTS run_path_aliases ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "run_id INTEGER NOT NULL,"
        "path TEXT NOT NULL UNIQUE,"
        "FOREIGN KEY(run_id) REFERENCES runs(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_run_path_aliases_run_id ON run_path_aliases(run_id);";
    if (!ExecuteSql(db, migrationSql, error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    if (!hasContentHash
        && !ExecuteSql(db, "ALTER TABLE runs ADD COLUMN content_hash TEXT;", error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    if (!ExecuteSql(db, "COMMIT;", error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    return true;
}

RunRecord ReadRunRow(SqliteApi& api, sqlite3_stmt* stmt)
{
    RunRecord record;
    record.videoPath = bean::util::PathFromUtf8(reinterpret_cast<const char*>(api.column_text(stmt, 0)));
    record.videoFileName = reinterpret_cast<const char*>(api.column_text(stmt, 1));
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 2)); text) {
        record.triggerReason = text;
    }
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 3)); text) {
        record.stopReason = text;
    }
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 4)); text) {
        record.result = text;
    }
    record.recordingStartedAt = FromIsoUtc(reinterpret_cast<const char*>(api.column_text(stmt, 5))).value_or(std::chrono::system_clock::time_point{});
    record.recordingEndedAt = FromIsoUtc(reinterpret_cast<const char*>(api.column_text(stmt, 6))).value_or(std::chrono::system_clock::time_point{});
    record.mythicRunStartedAt = FromIsoUtc(reinterpret_cast<const char*>(api.column_text(stmt, 7)));
    record.mythicRunEndedAt = FromIsoUtc(reinterpret_cast<const char*>(api.column_text(stmt, 8)));
    if (api.column_type(stmt, 9) != SQLITE_NULL) {
        record.challengeMapId = api.column_int(stmt, 9);
    }
    if (api.column_type(stmt, 10) != SQLITE_NULL) {
        record.keystoneLevel = api.column_int(stmt, 10);
    }
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 11)); text) {
        record.dungeonName = text;
    }
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 12)); text) {
        if (*text != '\0') {
            record.encoderPreset = text;
        }
    }
    if (const auto* text = reinterpret_cast<const char*>(api.column_text(stmt, 13)); text) {
        if (*text != '\0') {
            record.contentHash = text;
        }
    }
    return record;
}

bool MigrateUtf8Paths(sqlite3* db, std::string& error)
{
    auto& api = GetSqliteApi();
    if (!ExecuteSql(db,"BEGIN IMMEDIATE;",error)) return false;
    const auto migrate = [&](const char* selectSql, const char* updateSql, bool fileNames) {
        struct Row { int id; std::string path, name; };
        std::vector<Row> rows;
        sqlite3_stmt* statement = nullptr;
        if (api.prepare_v2(db,selectSql,-1,&statement,nullptr) != SQLITE_OK) return false;
        int code = SQLITE_OK;
        while ((code = api.step(statement)) == SQLITE_ROW) {
            const auto* path = reinterpret_cast<const char*>(api.column_text(statement,1));
            const auto* name = fileNames ? reinterpret_cast<const char*>(api.column_text(statement,2)) : nullptr;
            rows.push_back({api.column_int(statement,0),path ? path : "",name ? name : ""});
        }
        api.finalize(statement);
        if (code != SQLITE_DONE || api.prepare_v2(db,updateSql,-1,&statement,nullptr) != SQLITE_OK) return false;
        bool ok = true;
        for (const auto& row : rows) {
            const auto path = bean::util::ToUtf8(bean::util::PathFromUtf8(row.path));
            const auto name = bean::util::ToUtf8(bean::util::PathFromUtf8(row.name));
            if (path == row.path && (!fileNames || name == row.name)) continue;
            api.reset(statement); api.clear_bindings(statement);
            api.bind_text(statement,1,path.c_str(),-1,SQLITE_TRANSIENT);
            if (fileNames) api.bind_text(statement,2,name.c_str(),-1,SQLITE_TRANSIENT);
            api.bind_int(statement,fileNames ? 3 : 2,row.id);
            if (api.step(statement) != SQLITE_DONE) { ok = false; break; }
        }
        api.finalize(statement); return ok;
    };
    if (!migrate("SELECT id, video_path, video_file_name FROM runs;","UPDATE runs SET video_path=?, video_file_name=? WHERE id=?;",true)
        || !migrate("SELECT id, path FROM run_path_aliases;","UPDATE run_path_aliases SET path=? WHERE id=?;",false)) {
        std::string rollback; ExecuteSql(db,"ROLLBACK;",rollback);
        error = "Unable to migrate legacy recording paths; original database was preserved."; return false;
    }
    return ExecuteSql(db,"COMMIT;",error);
}

} // namespace

RunRepository::RunRepository()
{
    SettingsStore store;
    dbPath_ = store.GetConfigPath().parent_path() / "runs.db";
}

RunRepository::RunRepository(std::filesystem::path dbPath)
    : dbPath_(std::move(dbPath))
{
}

RunRepository::~RunRepository()
{
    std::scoped_lock lock(mutex_);
    if (db_ != nullptr) {
        GetSqliteApi().close(static_cast<sqlite3*>(db_));
        db_ = nullptr;
    }
}

bool RunRepository::Initialize(std::string& error)
{
    std::scoped_lock lock(mutex_);
    return EnsureInitialized(error);
}

bool RunRepository::EnsureInitialized(std::string& error)
{
    error.clear();
    if (!EnsureSqliteLoaded(error)) {
        return false;
    }
    if (initialized_) {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(dbPath_.parent_path(), ec);
    if (ec) {
        error = "Unable to create DB directory: " + ec.message();
        return false;
    }

    auto& api = GetSqliteApi();
    sqlite3* db = nullptr;
    const int openRc = api.open_v2(bean::util::ToUtf8(dbPath_).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (openRc != SQLITE_OK || !db) {
        error = "Unable to open runs database.";
        if (db) {
            api.close(db);
        }
        return false;
    }

    const char* schemaSql =
        "CREATE TABLE IF NOT EXISTS runs ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "video_path TEXT NOT NULL UNIQUE,"
        "video_file_name TEXT NOT NULL,"
        "trigger_reason TEXT,"
        "stop_reason TEXT,"
        "result TEXT,"
        "recording_started_at_utc TEXT NOT NULL,"
        "recording_ended_at_utc TEXT NOT NULL,"
        "mythic_started_at_utc TEXT,"
        "mythic_ended_at_utc TEXT,"
        "challenge_map_id INTEGER,"
        "keystone_level INTEGER,"
        "dungeon_name TEXT,"
        "encoder_preset TEXT,"
        "content_hash TEXT"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_runs_video_file_name ON runs(video_file_name);"
        "CREATE TABLE IF NOT EXISTS run_path_aliases ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "run_id INTEGER NOT NULL,"
        "path TEXT NOT NULL UNIQUE,"
        "FOREIGN KEY(run_id) REFERENCES runs(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_run_path_aliases_run_id ON run_path_aliases(run_id);"
        "CREATE TABLE IF NOT EXISTS run_participants ("
        "id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "run_id INTEGER NOT NULL,"
        "unit_guid TEXT NOT NULL,"
        "player_name TEXT,"
        "realm TEXT,"
        "region TEXT,"
        "spec_id INTEGER,"
        "FOREIGN KEY(run_id) REFERENCES runs(id) ON DELETE CASCADE"
        ");"
        "CREATE UNIQUE INDEX IF NOT EXISTS idx_run_participants_run_guid ON run_participants(run_id, unit_guid);";
    const bool ok = ExecuteSql(db, schemaSql, error);
    if (!ok) {
        api.close(db);
        return false;
    }

    int userVersion = 0;
    if (!GetSqliteUserVersion(db, userVersion, error)) {
        api.close(db);
        return false;
    }
    // Version 0/1: legacy DBs may still have denormalized spec_name/class_name
    // columns. Version 2 is the participant schema without those columns.
    // Version 3 adds encoder_preset to runs.
    if (userVersion < 2) {
        if (!MigrateRunParticipantsSchema(db, error)) {
            api.close(db);
            return false;
        }
    }
    if (userVersion < 3) {
        if (!MigrateAddEncoderPresetColumn(db, error)) {
            api.close(db);
            return false;
        }
    }
    if (userVersion < 4) {
        if (!MigrateRecordingIdentity(db, error)) {
            api.close(db);
            return false;
        }
    }
    if (userVersion < 5 && !MigrateUtf8Paths(db,error)) { api.close(db); return false; }
    if (userVersion < kRunsDbUserVersion) {
        if (!SetSqliteUserVersion(db, kRunsDbUserVersion, error)) {
            api.close(db);
            return false;
        }
    }

    {
        const char* manualDungeonBackfillSql =
            "UPDATE runs "
            "SET dungeon_name = 'Manual Recording' "
            "WHERE trigger_reason = 'manual' "
            "AND (dungeon_name IS NULL OR dungeon_name = '');";
        if (!ExecuteSql(db, manualDungeonBackfillSql, error)) {
            api.close(db);
            return false;
        }
    }

    ExecuteSql(db, "PRAGMA foreign_keys = ON;", error);
    error.clear();

    // Kept open for the repository's lifetime; mutex_ serializes all use.
    db_ = db;
    initialized_ = true;
    return true;
}

bool RunRepository::UpsertRun(const RunRecord& record, std::string& error)
{
    std::scoped_lock lock(mutex_);
    if (!EnsureInitialized(error)) {
        return false;
    }

    auto& api = GetSqliteApi();
    auto* db = static_cast<sqlite3*>(db_);
    if (!ExecuteSql(db, "BEGIN IMMEDIATE TRANSACTION;", error)) {
        return false;
    }

    const char* sql =
        "INSERT INTO runs ("
        "video_path, video_file_name, trigger_reason, stop_reason, result,"
        "recording_started_at_utc, recording_ended_at_utc, mythic_started_at_utc, mythic_ended_at_utc,"
        "challenge_map_id, keystone_level, dungeon_name, encoder_preset, content_hash"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(video_path) DO UPDATE SET "
        "video_file_name=excluded.video_file_name,"
        "trigger_reason=excluded.trigger_reason,"
        "stop_reason=excluded.stop_reason,"
        "result=excluded.result,"
        "recording_started_at_utc=excluded.recording_started_at_utc,"
        "recording_ended_at_utc=excluded.recording_ended_at_utc,"
        "mythic_started_at_utc=excluded.mythic_started_at_utc,"
        "mythic_ended_at_utc=excluded.mythic_ended_at_utc,"
        "challenge_map_id=excluded.challenge_map_id,"
        "keystone_level=excluded.keystone_level,"
        "dungeon_name=excluded.dungeon_name,"
        "encoder_preset=excluded.encoder_preset,"
        "content_hash=COALESCE(excluded.content_hash, runs.content_hash);";

    sqlite3_stmt* stmt = nullptr;
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK || !stmt) {
        error = "Unable to prepare run upsert statement.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }

    api.bind_text(stmt, 1, bean::util::ToUtf8(record.videoPath).c_str(), -1, SQLITE_TRANSIENT);
    api.bind_text(stmt, 2, record.videoFileName.c_str(), -1, SQLITE_TRANSIENT);
    BindTextOrNull(stmt, 3, record.triggerReason.empty() ? std::optional<std::string>{} : std::optional<std::string>{record.triggerReason});
    BindTextOrNull(stmt, 4, record.stopReason.empty() ? std::optional<std::string>{} : std::optional<std::string>{record.stopReason});
    BindTextOrNull(stmt, 5, record.result.empty() ? std::optional<std::string>{} : std::optional<std::string>{record.result});
    const auto started = ToIsoUtc(record.recordingStartedAt);
    const auto ended = ToIsoUtc(record.recordingEndedAt);
    api.bind_text(stmt, 6, started.c_str(), -1, SQLITE_TRANSIENT);
    api.bind_text(stmt, 7, ended.c_str(), -1, SQLITE_TRANSIENT);
    BindTextOrNull(stmt, 8, record.mythicRunStartedAt.has_value() ? std::optional<std::string>{ToIsoUtc(*record.mythicRunStartedAt)} : std::nullopt);
    BindTextOrNull(stmt, 9, record.mythicRunEndedAt.has_value() ? std::optional<std::string>{ToIsoUtc(*record.mythicRunEndedAt)} : std::nullopt);
    BindIntOrNull(stmt, 10, record.challengeMapId);
    BindIntOrNull(stmt, 11, record.keystoneLevel);
    BindTextOrNull(stmt, 12, record.dungeonName);
    BindTextOrNull(stmt, 13, record.encoderPreset);
    BindTextOrNull(stmt, 14, record.contentHash);

    const int stepRc = api.step(stmt);
    api.finalize(stmt);
    if (stepRc != SQLITE_DONE) {
        error = "Failed to upsert run record.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }

    const char* findRunIdSql = "SELECT id FROM runs WHERE video_path = ?;";
    sqlite3_stmt* findRunIdStmt = nullptr;
    if (api.prepare_v2(db, findRunIdSql, -1, &findRunIdStmt, nullptr) != SQLITE_OK || !findRunIdStmt) {
        error = "Unable to prepare run id query statement.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_text(findRunIdStmt, 1, bean::util::ToUtf8(record.videoPath).c_str(), -1, SQLITE_TRANSIENT);
    const int runIdStepRc = api.step(findRunIdStmt);
    if (runIdStepRc != SQLITE_ROW) {
        api.finalize(findRunIdStmt);
        error = "Unable to fetch run id for participant upsert.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    const int runId = api.column_int(findRunIdStmt, 0);
    api.finalize(findRunIdStmt);

    const char* deleteParticipantsSql = "DELETE FROM run_participants WHERE run_id = ?;";
    sqlite3_stmt* deleteStmt = nullptr;
    if (api.prepare_v2(db, deleteParticipantsSql, -1, &deleteStmt, nullptr) != SQLITE_OK || !deleteStmt) {
        error = "Unable to prepare participant delete statement.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_int(deleteStmt, 1, runId);
    const int deleteStepRc = api.step(deleteStmt);
    api.finalize(deleteStmt);
    if (deleteStepRc != SQLITE_DONE) {
        error = "Failed to clear existing run participants.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }

    if (!record.participants.empty()) {
        const char* insertParticipantSql =
            "INSERT INTO run_participants ("
            "run_id, unit_guid, player_name, realm, region, spec_id"
            ") VALUES (?, ?, ?, ?, ?, ?);";

        // Prepared once and reset per row rather than re-prepared inside the
        // loop, which cost a compile per participant.
        sqlite3_stmt* participantStmt = nullptr;
        if (api.prepare_v2(db, insertParticipantSql, -1, &participantStmt, nullptr) != SQLITE_OK || !participantStmt) {
            error = "Unable to prepare participant insert statement.";
            ExecuteSql(db, "ROLLBACK;", error);
            return false;
        }

        for (const auto& participant : record.participants) {
            api.reset(participantStmt);
            api.clear_bindings(participantStmt);

            api.bind_int(participantStmt, 1, runId);
            api.bind_text(participantStmt, 2, participant.guid.c_str(), -1, SQLITE_TRANSIENT);
            BindTextOrNull(participantStmt, 3, participant.name);
            BindTextOrNull(participantStmt, 4, participant.realm);
            BindTextOrNull(participantStmt, 5, participant.region);
            BindIntOrNull(participantStmt, 6, participant.specId);

            if (api.step(participantStmt) != SQLITE_DONE) {
                api.finalize(participantStmt);
                error = "Failed to insert run participant.";
                ExecuteSql(db, "ROLLBACK;", error);
                return false;
            }
        }
        api.finalize(participantStmt);
    }

    if (!ExecuteSql(db, "COMMIT;", error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }

    return true;
}

bool RunRepository::SetContentHash(const std::filesystem::path& videoPath, const std::string& contentHash, std::string& error)
{
    std::scoped_lock lock(mutex_); return SetContentHashLocked(videoPath,contentHash,error);
}

bool RunRepository::SetContentHashIfUnchanged(const std::filesystem::path& videoPath,
    const std::filesystem::path& hashedFile, const std::string& contentHash,
    std::uintmax_t size, std::filesystem::file_time_type writeTime, std::string& error)
{
    std::scoped_lock lock(mutex_);
    std::error_code sizeError, timeError;
    const auto currentSize = std::filesystem::file_size(hashedFile,sizeError);
    const auto currentTime = std::filesystem::last_write_time(hashedFile,timeError);
    if (sizeError || timeError || currentSize != size || currentTime != writeTime) {
        error = "Recording changed while hashing."; return false;
    }
    return SetContentHashLocked(videoPath,contentHash,error);
}

bool RunRepository::SetContentHashLocked(
    const std::filesystem::path& videoPath,
    const std::string& contentHash,
    std::string& error)
{
    if (!EnsureInitialized(error)) {
        return false;
    }
    auto& api = GetSqliteApi();
    auto* db = static_cast<sqlite3*>(db_);
    sqlite3_stmt* stmt = nullptr;
    if (api.prepare_v2(
            db,
            "UPDATE runs SET content_hash = ? WHERE video_path = ?;",
            -1,
            &stmt,
            nullptr)
        != SQLITE_OK
        || !stmt) {
        error = "Unable to prepare recording hash update.";
        return false;
    }
    api.bind_text(stmt, 1, contentHash.c_str(), -1, SQLITE_TRANSIENT);
    const auto pathText = bean::util::ToUtf8(videoPath);
    api.bind_text(stmt, 2, pathText.c_str(), -1, SQLITE_TRANSIENT);
    const int stepRc = api.step(stmt);
    api.finalize(stmt);
    if (stepRc != SQLITE_DONE) {
        error = "Failed to save recording content hash.";
        return false;
    }
    return true;
}

bool RunRepository::RelocateRun(
    const std::filesystem::path& oldVideoPath,
    const std::filesystem::path& newVideoPath,
    std::string& error)
{
    std::scoped_lock lock(mutex_);
    if (!EnsureInitialized(error)) {
        return false;
    }
    if (oldVideoPath.empty() || newVideoPath.empty()
        || oldVideoPath.lexically_normal() == newVideoPath.lexically_normal()) {
        return true;
    }

    auto& api = GetSqliteApi();
    auto* db = static_cast<sqlite3*>(db_);
    if (!ExecuteSql(db, "BEGIN IMMEDIATE TRANSACTION;", error)) {
        return false;
    }

    const auto oldPathText = bean::util::ToUtf8(oldVideoPath);
    const auto newPathText = bean::util::ToUtf8(newVideoPath);
    sqlite3_stmt* lookupStmt = nullptr;
    if (api.prepare_v2(
            db,
            "SELECT id FROM runs WHERE video_path = ?;",
            -1,
            &lookupStmt,
            nullptr)
        != SQLITE_OK
        || !lookupStmt) {
        error = "Unable to prepare recording relocation lookup.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_text(lookupStmt, 1, oldPathText.c_str(), -1, SQLITE_TRANSIENT);
    if (api.step(lookupStmt) != SQLITE_ROW) {
        api.finalize(lookupStmt);
        error = "Recording relocation source was not found.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    const int runId = api.column_int(lookupStmt, 0);
    api.finalize(lookupStmt);

    sqlite3_stmt* conflictStmt = nullptr;
    if (api.prepare_v2(
            db,
            "SELECT id FROM runs WHERE video_path = ? "
            "UNION SELECT run_id FROM run_path_aliases WHERE path = ? LIMIT 1;",
            -1,
            &conflictStmt,
            nullptr)
        != SQLITE_OK
        || !conflictStmt) {
        error = "Unable to prepare recording relocation conflict check.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_text(conflictStmt, 1, newPathText.c_str(), -1, SQLITE_TRANSIENT);
    api.bind_text(conflictStmt, 2, newPathText.c_str(), -1, SQLITE_TRANSIENT);
    const int conflictRc = api.step(conflictStmt);
    if (conflictRc == SQLITE_ROW && api.column_int(conflictStmt, 0) != runId) {
        api.finalize(conflictStmt);
        error = "Recording relocation target belongs to another run.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.finalize(conflictStmt);

    sqlite3_stmt* aliasStmt = nullptr;
    if (api.prepare_v2(
            db,
            "INSERT OR IGNORE INTO run_path_aliases (run_id, path) VALUES (?, ?);",
            -1,
            &aliasStmt,
            nullptr)
        != SQLITE_OK
        || !aliasStmt) {
        error = "Unable to prepare recording relocation alias insert.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_int(aliasStmt, 1, runId);
    api.bind_text(aliasStmt, 2, oldPathText.c_str(), -1, SQLITE_TRANSIENT);
    if (api.step(aliasStmt) != SQLITE_DONE) {
        api.finalize(aliasStmt);
        error = "Failed to preserve the old recording path.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.finalize(aliasStmt);

    sqlite3_stmt* removeAliasStmt = nullptr;
    if (api.prepare_v2(
            db,
            "DELETE FROM run_path_aliases WHERE run_id = ? AND path = ?;",
            -1,
            &removeAliasStmt,
            nullptr)
        != SQLITE_OK
        || !removeAliasStmt) {
        error = "Unable to prepare recording relocation alias cleanup.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.bind_int(removeAliasStmt, 1, runId);
    api.bind_text(removeAliasStmt, 2, newPathText.c_str(), -1, SQLITE_TRANSIENT);
    if (api.step(removeAliasStmt) != SQLITE_DONE) {
        api.finalize(removeAliasStmt);
        error = "Failed to clean up the recording relocation alias.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.finalize(removeAliasStmt);

    sqlite3_stmt* updateStmt = nullptr;
    if (api.prepare_v2(
            db,
            "UPDATE runs SET video_path = ?, video_file_name = ? WHERE id = ?;",
            -1,
            &updateStmt,
            nullptr)
        != SQLITE_OK
        || !updateStmt) {
        error = "Unable to prepare recording relocation update.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    const auto newFileName = bean::util::ToUtf8(newVideoPath.filename());
    api.bind_text(updateStmt, 1, newPathText.c_str(), -1, SQLITE_TRANSIENT);
    api.bind_text(updateStmt, 2, newFileName.c_str(), -1, SQLITE_TRANSIENT);
    api.bind_int(updateStmt, 3, runId);
    if (api.step(updateStmt) != SQLITE_DONE) {
        api.finalize(updateStmt);
        error = "Failed to update the relocated recording path.";
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    api.finalize(updateStmt);

    if (!ExecuteSql(db, "COMMIT;", error)) {
        ExecuteSql(db, "ROLLBACK;", error);
        return false;
    }
    return true;
}

std::optional<RunRecord> RunRepository::GetRunByVideoPath(const std::filesystem::path& videoPath, std::string& error)
{
    std::scoped_lock lock(mutex_);
    if (!EnsureInitialized(error)) {
        return std::nullopt;
    }
    return ReadRunByVideoPathLocked(videoPath, error);
}

std::optional<RunRecord> RunRepository::ReadRunByVideoPathLocked(
    const std::filesystem::path& videoPath, std::string& error)
{
    auto& api = GetSqliteApi();
    auto* db = static_cast<sqlite3*>(db_);

    const char* sql =
        "SELECT video_path, video_file_name, trigger_reason, stop_reason, result, "
        "recording_started_at_utc, recording_ended_at_utc, mythic_started_at_utc, mythic_ended_at_utc, "
        "challenge_map_id, keystone_level, dungeon_name, encoder_preset, content_hash, id "
        "FROM runs WHERE video_path = ? "
        "OR id IN (SELECT run_id FROM run_path_aliases WHERE path = ?) "
        "LIMIT 1;";

    sqlite3_stmt* stmt = nullptr;
    if (api.prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK || !stmt) {
        error = "Unable to prepare run query statement.";
        return std::nullopt;
    }
    const auto videoPathText = bean::util::ToUtf8(videoPath);
    api.bind_text(stmt, 1, videoPathText.c_str(), -1, SQLITE_TRANSIENT);
    api.bind_text(stmt, 2, videoPathText.c_str(), -1, SQLITE_TRANSIENT);

    const int stepRc = api.step(stmt);
    if (stepRc != SQLITE_ROW) {
        api.finalize(stmt);
        return std::nullopt;
    }

    auto record = ReadRunRow(api, stmt);
    const int runId = api.column_int(stmt, 14);

    api.finalize(stmt);

    const char* participantSql =
        "SELECT unit_guid, player_name, realm, region, spec_id "
        "FROM run_participants WHERE run_id = ? ORDER BY COALESCE(player_name, ''), unit_guid;";
    sqlite3_stmt* participantStmt = nullptr;
    if (api.prepare_v2(db, participantSql, -1, &participantStmt, nullptr) != SQLITE_OK || !participantStmt) {
        error = "Unable to prepare run participant query statement.";
        return std::nullopt;
    }
    api.bind_int(participantStmt, 1, runId);
    while (api.step(participantStmt) == SQLITE_ROW) {
        RunRecord::Participant participant;
        if (const auto* guidText = reinterpret_cast<const char*>(api.column_text(participantStmt, 0)); guidText) {
            participant.guid = guidText;
        }
        if (const auto* text = reinterpret_cast<const char*>(api.column_text(participantStmt, 1)); text) {
            participant.name = text;
        }
        if (const auto* text = reinterpret_cast<const char*>(api.column_text(participantStmt, 2)); text) {
            participant.realm = text;
        }
        if (const auto* text = reinterpret_cast<const char*>(api.column_text(participantStmt, 3)); text) {
            participant.region = text;
        }
        if (api.column_type(participantStmt, 4) != SQLITE_NULL) {
            participant.specId = api.column_int(participantStmt, 4);
            if (const auto specInfo = log::ResolveSpecInfo(*participant.specId); specInfo.has_value()) {
                participant.specName = specInfo->specName;
                participant.className = specInfo->className;
            }
        }
        if (!participant.guid.empty()) {
            record.participants.push_back(std::move(participant));
        }
    }
    api.finalize(participantStmt);

    const char* aliasSql = "SELECT path FROM run_path_aliases WHERE run_id = ? ORDER BY id;";
    sqlite3_stmt* aliasStmt = nullptr;
    if (api.prepare_v2(db, aliasSql, -1, &aliasStmt, nullptr) != SQLITE_OK || !aliasStmt) {
        error = "Unable to prepare run path alias query.";
        return std::nullopt;
    }
    api.bind_int(aliasStmt, 1, runId);
    while (api.step(aliasStmt) == SQLITE_ROW) {
        if (const auto* text = reinterpret_cast<const char*>(api.column_text(aliasStmt, 0)); text) {
            record.pathAliases.push_back(bean::util::PathFromUtf8(text));
        }
    }
    api.finalize(aliasStmt);

    return record;
}

std::vector<RunRecord> RunRepository::ListRuns(std::string& error)
{
    std::scoped_lock lock(mutex_);
    std::vector<RunRecord> runs;
    if (!EnsureInitialized(error)) return runs;
    auto& api = GetSqliteApi();
    auto* db = static_cast<sqlite3*>(db_);
    std::unordered_map<int, std::size_t> byId;
    const auto query = [&](const char* sql, auto consume) {
        sqlite3_stmt* statement = nullptr;
        if (api.prepare_v2(db,sql,-1,&statement,nullptr) != SQLITE_OK || !statement) {
            error = "Unable to prepare recording snapshot."; return false;
        }
        int code = SQLITE_OK;
        while ((code = api.step(statement)) == SQLITE_ROW) consume(statement);
        api.finalize(statement);
        if (code != SQLITE_DONE) { error = "Unable to read recording snapshot."; return false; }
        return true;
    };
    if (!query("SELECT video_path, video_file_name, trigger_reason, stop_reason, result, "
        "recording_started_at_utc, recording_ended_at_utc, mythic_started_at_utc, mythic_ended_at_utc, "
        "challenge_map_id, keystone_level, dungeon_name, encoder_preset, content_hash, id FROM runs;",
        [&](sqlite3_stmt* row) { byId[api.column_int(row,14)] = runs.size(); runs.push_back(ReadRunRow(api,row)); })) return {};
    if (!query("SELECT unit_guid, player_name, realm, region, spec_id, run_id FROM run_participants "
        "ORDER BY run_id, COALESCE(player_name, ''), unit_guid;", [&](sqlite3_stmt* row) {
            const auto found = byId.find(api.column_int(row,5));
            if (found == byId.end()) return;
            RunRecord::Participant participant;
            const auto text = [&](int index) -> std::optional<std::string> {
                const auto* value = reinterpret_cast<const char*>(api.column_text(row,index));
                return value ? std::optional<std::string>(value) : std::nullopt;
            };
            participant.guid = text(0).value_or("");
            participant.name = text(1); participant.realm = text(2); participant.region = text(3);
            if (api.column_type(row,4) != SQLITE_NULL) {
                participant.specId = api.column_int(row,4);
                if (const auto info = log::ResolveSpecInfo(*participant.specId)) {
                    participant.specName = info->specName; participant.className = info->className;
                }
            }
            if (!participant.guid.empty()) runs[found->second].participants.push_back(std::move(participant));
        })) return {};
    if (!query("SELECT path, run_id FROM run_path_aliases ORDER BY id;", [&](sqlite3_stmt* row) {
        const auto found = byId.find(api.column_int(row,1));
        const auto* text = reinterpret_cast<const char*>(api.column_text(row,0));
        if (found != byId.end() && text) runs[found->second].pathAliases.push_back(bean::util::PathFromUtf8(text));
    })) return {};
    return runs;
}

std::filesystem::path RunRepository::GetDatabasePath() const
{
    return dbPath_;
}

} // namespace bean::core
