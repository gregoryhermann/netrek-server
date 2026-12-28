/*
 * db.c - the player database, an SQLite file with a row for each player.
 *
 * A row has the player's statistics as the server keeps them in memory,
 * and an Argon2id hash of the password.  The hash never leaves this file.
 *
 * Several processes use the database at once.  Each function opens and
 * closes it, so that none keeps it locked, or passes it on to a child.
 */
#include "copyright.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/random.h>
#endif
#include "defs.h"

#include "struct.h"
#include "data.h"
#include "proto.h"
#include "sqlite3.h"
#include "argon2.h"

/* how long to wait for another process to finish with the database */
#define BUSY_MS 2000

/* the least that OWASP recommends for Argon2id, about 20ms of work */
#define HASH_PASSES 2
#define HASH_KIB 19456
#define HASH_THREADS 1
#define SALT_LEN 16
#define HASH_LEN 32
#define HASH_TEXT_LEN 128	/* room for the above, encoded as text */

/* a new player never gets the id of one removed, as statistics may yet be
   saved, or have been published, under the old id */
static const char schema[] =
  "CREATE TABLE IF NOT EXISTS players ("
  " id INTEGER PRIMARY KEY AUTOINCREMENT,"
  " name TEXT NOT NULL UNIQUE,"
  " password TEXT,"		/* NULL if none is set, so can't log in */
  " stats BLOB NOT NULL)";	/* struct stats */

static void db_error(sqlite3 *db, const char *what)
{
  ERROR(1,("db.c: %s: %s: %s\n", what, PlayerFile, sqlite3_errmsg(db)));
}

static int db_exec(sqlite3 *db, const char *sql)
{
  if (sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK) return 1;
  db_error(db, sql);
  return 0;
}

/* open the database, returns NULL on failure, or if there is none yet and
   it is not to be created */
static sqlite3 *db_open(int create)
{
  sqlite3 *db;
  int flags = SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0);

  if (!create && access(PlayerFile, F_OK) != 0) return NULL;
  if (sqlite3_open_v2(PlayerFile, &db, flags, NULL) != SQLITE_OK) {
    db_error(db, "open");
    sqlite3_close(db);
    return NULL;
  }
  sqlite3_busy_timeout(db, BUSY_MS);
  if (create && !db_exec(db, schema)) {
    sqlite3_close(db);
    return NULL;
  }
  return db;
}

static sqlite3_stmt *db_prepare(sqlite3 *db, const char *sql)
{
  sqlite3_stmt *stmt;

  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK)
    db_error(db, sql);
  return stmt;			/* NULL on failure, safe to use as such */
}

/* run a statement that returns no rows, and make it ready to run again */
static int db_run(sqlite3_stmt *stmt)
{
  if (stmt == NULL) return SQLITE_ERROR;
  sqlite3_step(stmt);
  return sqlite3_reset(stmt);
}

static void bind_name(sqlite3_stmt *stmt, int column, const char *name)
{
  sqlite3_bind_text(stmt, column, name, -1, SQLITE_STATIC);
}

static void bind_stats(sqlite3_stmt *stmt, int column,
		       const struct stats *stats)
{
  sqlite3_bind_blob(stmt, column, stats, sizeof(*stats), SQLITE_STATIC);
}

/* read a row of id, name and stats, returns 0 if it is not usable */
static int read_row(sqlite3_stmt *stmt, struct statentry *player)
{
  memset(player, 0, sizeof(*player));
  player->id = sqlite3_column_int(stmt, 0);
  snprintf(player->name, sizeof(player->name), "%s",
	   (const char *) sqlite3_column_text(stmt, 1));
  if (sqlite3_column_bytes(stmt, 2) != sizeof(player->stats)) {
    ERROR(1,("db.c: %s: '%s' was saved by a server built with other options, "
	     "check LTD_STATS, LTD_PER_RACE and GENO_COUNT\n",
	     PlayerFile, player->name));
    return 0;
  }
  memcpy(&player->stats, sqlite3_column_blob(stmt, 2), sizeof(player->stats));
  return 1;
}

/* given a name, find the player, returns their id, or -1 */
int findplayer(const char *name, struct statentry *player)
{
  sqlite3 *db = db_open(0);
  sqlite3_stmt *stmt;
  int rc, id = -1;

  if (db != NULL) {
    stmt = db_prepare(db, "SELECT id, name, stats FROM players WHERE name = ?");
    bind_name(stmt, 1, name);
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
      if (read_row(stmt, player)) id = player->id;
    } else if (rc != SQLITE_DONE) {
      db_error(db, "findplayer");
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);
  }
  if (id == -1) strcpy(player->name, name);
  ERROR(8,("db.c: findplayer: '%s' has id %d\n", name, id));
  return id;
}

/* a login sends no more of a password than this, so ignore any more */
static size_t password_len(const char *password)
{
  return strnlen(password, NAME_LEN - 1);
}

static int hash_password(const char *password, char *hash)
{
  unsigned char salt[SALT_LEN];
  int rc;

  if (getentropy(salt, sizeof(salt)) != 0) {
    ERROR(1,("db.c: hash_password: no random numbers\n"));
    return 0;
  }
  rc = argon2id_hash_encoded(HASH_PASSES, HASH_KIB, HASH_THREADS,
			     password, password_len(password),
			     salt, sizeof(salt), HASH_LEN,
			     hash, HASH_TEXT_LEN);
  if (rc == ARGON2_OK) return 1;
  ERROR(1,("db.c: hash_password: %s\n", argon2_error_message(rc)));
  return 0;
}

/* returns 1 if this is the player's password, or 0 */
int checkpassword(int id, const char *password)
{
  sqlite3 *db = db_open(0);
  sqlite3_stmt *stmt;
  char hash[HASH_TEXT_LEN] = "";
  int rc;

  if (db == NULL) return 0;
  stmt = db_prepare(db, "SELECT password FROM players WHERE id = ?");
  sqlite3_bind_int(stmt, 1, id);
  rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW && sqlite3_column_type(stmt, 0) != SQLITE_NULL)
    snprintf(hash, sizeof(hash), "%s",
	     (const char *) sqlite3_column_text(stmt, 0));
  else if (rc != SQLITE_ROW && rc != SQLITE_DONE)
    db_error(db, "checkpassword");
  sqlite3_finalize(stmt);
  sqlite3_close(db);

  if (hash[0] == '\0') return 0;
  return argon2id_verify(hash, password, password_len(password)) == ARGON2_OK;
}

/* returns 1 if the password was changed, or 0 */
int setpassword(int id, const char *password)
{
  sqlite3 *db;
  sqlite3_stmt *stmt;
  char hash[HASH_TEXT_LEN];
  int changed = 0;

  if (!hash_password(password, hash)) return 0;
  db = db_open(0);
  if (db == NULL) return 0;
  stmt = db_prepare(db, "UPDATE players SET password = ? WHERE id = ?");
  sqlite3_bind_text(stmt, 1, hash, -1, SQLITE_STATIC);
  sqlite3_bind_int(stmt, 2, id);
  if (db_run(stmt) != SQLITE_OK)
    db_error(db, "setpassword");
  else
    changed = sqlite3_changes(db);
  sqlite3_finalize(stmt);
  sqlite3_close(db);
  return changed;
}

/* save a player's statistics, if they are not a guest */
void savestats_of(const struct player *player)
{
  sqlite3 *db;
  sqlite3_stmt *stmt;

  if (player->p_pos < 0) return;
  db = db_open(0);
  if (db == NULL) return;
  /* do not wait for the disk, as the game would stop meanwhile.  If the
     computer crashes then recent statistics may be lost. */
  db_exec(db, "PRAGMA synchronous = OFF");
  stmt = db_prepare(db, "UPDATE players SET stats = ? WHERE id = ?");
  bind_stats(stmt, 1, &player->p_stats);
  sqlite3_bind_int(stmt, 2, player->p_pos);
  if (db_run(stmt) != SQLITE_OK) db_error(db, "savestats");
  sqlite3_finalize(stmt);
  sqlite3_close(db);
}

void savestats(void)
{
  if (me->p_pos < 0) return;
  /* Do not save stats for observers.  This is corrupting the DB. -da */
  if (Observer) return;
  me->p_stats.st_lastlogin = time(NULL);
  savestats_of(me);
}

/* add a player, returns their id, or NEWPLAYER_EXISTS if the name has been
   added since the caller looked for it, or -1 on failure */
int newplayer(const struct statentry *player, const char *password)
{
  sqlite3 *db;
  sqlite3_stmt *stmt;
  char hash[HASH_TEXT_LEN];
  int rc, id = -1;

  ERROR(8,("db.c: newplayer: adding '%s'\n", player->name));
  if (!hash_password(password, hash)) return -1;
  db = db_open(1);
  if (db == NULL) return -1;
  stmt = db_prepare(db,
    "INSERT INTO players (name, password, stats) VALUES (?, ?, ?)");
  bind_name(stmt, 1, player->name);
  sqlite3_bind_text(stmt, 2, hash, -1, SQLITE_STATIC);
  bind_stats(stmt, 3, &player->stats);
  rc = db_run(stmt);
  if (rc == SQLITE_OK) id = (int) sqlite3_last_insert_rowid(db);
  else if (rc == SQLITE_CONSTRAINT) id = NEWPLAYER_EXISTS;
  else db_error(db, "newplayer");
  sqlite3_finalize(stmt);
  sqlite3_close(db);
  ERROR(8,("db.c: newplayer: '%s' has id %d\n", player->name, id));
  return id;
}

/* read every player, in the order that they were added, into memory that the
   caller may free, returns how many, or -1 on failure.  For the tools. */
int loadplayers(struct statentry **players)
{
  sqlite3 *db;
  sqlite3_stmt *stmt;
  struct statentry *list = NULL, *more;
  int count = 0, room = 0, rc;

  *players = NULL;
  db = db_open(0);
  if (db == NULL) {
    fprintf(stderr, "%s: can't open the player database\n", PlayerFile);
    return -1;
  }
  stmt = db_prepare(db, "SELECT id, name, stats FROM players ORDER BY id");
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (count == room) {
      room = room ? room * 2 : 512;
      more = realloc(list, room * sizeof(*list));
      if (more == NULL) {
	rc = SQLITE_NOMEM;
	break;
      }
      list = more;
    }
    if (!read_row(stmt, &list[count])) {
      rc = SQLITE_MISMATCH;	/* or a tool may save without this player */
      break;
    }
    count++;
  }
  if (rc != SQLITE_DONE) {
    fprintf(stderr, "%s: can't read the player database: %s\n", PlayerFile,
	    sqlite3_errstr(rc));
    free(list);
    count = -1;
  }
  sqlite3_finalize(stmt);
  sqlite3_close(db);
  if (count >= 0) *players = list;
  return count;
}

/* Make these the only players, creating the database if there is none.  A
   player with an id is that player, perhaps renamed.  One without is the
   player of that name, or else is added, without a password.  All is saved
   or nothing, returns 1 or 0.  For the tools. */
int saveplayers(const struct statentry *players, int count)
{
  sqlite3 *db = db_open(1);
  sqlite3_stmt *keep, *update, *insert;
  int i, ok;

  if (db == NULL) return 0;
  ok = db_exec(db, "CREATE TEMP TABLE keep (id INTEGER, name TEXT UNIQUE)")
    && db_exec(db, "BEGIN IMMEDIATE");

  keep = db_prepare(db, "INSERT INTO keep VALUES (?, ?)");
  for (i = 0; ok && i < count; i++) {
    sqlite3_bind_int(keep, 1, players[i].id);
    bind_name(keep, 2, players[i].name);
    if (db_run(keep) != SQLITE_OK) {
      fprintf(stderr, "%s: can't save '%s', is it there twice?\n",
	      PlayerFile, players[i].name);
      ok = 0;
    }
  }
  sqlite3_finalize(keep);

  ok = ok && db_exec(db, "DELETE FROM players"
    " WHERE id NOT IN (SELECT id FROM keep WHERE id > 0)"
    " AND name NOT IN (SELECT name FROM keep WHERE id = 0)");

  update = db_prepare(db, "UPDATE players SET name = ?, stats = ? WHERE id = ?");
  insert = db_prepare(db, "INSERT INTO players (name, stats) VALUES (?, ?)"
    " ON CONFLICT (name) DO UPDATE SET stats = excluded.stats");
  for (i = 0; ok && i < count; i++) {
    sqlite3_stmt *stmt = players[i].id > 0 ? update : insert;

    bind_name(stmt, 1, players[i].name);
    bind_stats(stmt, 2, &players[i].stats);
    if (stmt == update) sqlite3_bind_int(stmt, 3, players[i].id);
    if (db_run(stmt) != SQLITE_OK) {
      db_error(db, players[i].name);
      ok = 0;
    }
  }
  sqlite3_finalize(update);
  sqlite3_finalize(insert);

  ok = ok && db_exec(db, "COMMIT");
  sqlite3_close(db);		/* undoes it all if not committed */
  return ok;
}

/* copy the database to a new file, returns 1, or 0 on failure */
int copyplayers(const char *name)
{
  sqlite3 *db = db_open(0);
  sqlite3_stmt *stmt;
  int ok;

  if (db == NULL) return 0;
  stmt = db_prepare(db, "VACUUM INTO ?");
  bind_name(stmt, 1, name);
  ok = db_run(stmt) == SQLITE_OK;
  if (!ok) db_error(db, "copyplayers");
  sqlite3_finalize(stmt);
  sqlite3_close(db);
  return ok;
}
