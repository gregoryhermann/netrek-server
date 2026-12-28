/* Check the player database: accounts, passwords, and what the tools do. */

#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "defs.h"
#include "struct.h"
#include "data.h"
#include "proto.h"
#include "sqlite3.h"

#define CHECK(x) \
  do { \
    if (!(x)) { \
      printf("db.c:%d: failed: %s\n", __LINE__, #x); \
      exit(1); \
    } \
  } while (0)

static struct statentry make(const char *name, int rank)
{
  struct statentry player;

  memset(&player, 0, sizeof(player));
  strcpy(player.name, name);
  player.stats.st_rank = rank;
  return player;
}

/* the first column of the first row, or "" */
static const char *query(const char *sql)
{
  static char text[256];
  sqlite3 *db;
  sqlite3_stmt *stmt;
  const char *value;

  CHECK(sqlite3_open(PlayerFile, &db) == SQLITE_OK);
  CHECK(sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK);
  sqlite3_step(stmt);
  value = (const char *) sqlite3_column_text(stmt, 0);
  snprintf(text, sizeof(text), "%s", value ? value : "");
  sqlite3_finalize(stmt);
  sqlite3_close(db);
  return text;
}

static void test_passwords(void)
{
  struct statentry kirk = make("kirk", 3), found;
  char first[256];
  int id, spock;

  CHECK(findplayer("kirk", &found) == -1);	/* no database yet */
  CHECK(strcmp(found.name, "kirk") == 0);
  CHECK(access(PlayerFile, F_OK) != 0);

  id = newplayer(&kirk, "enterprise");
  CHECK(id > 0);
  CHECK(newplayer(&kirk, "other") == NEWPLAYER_EXISTS);
  CHECK(findplayer("kirk", &found) == id);
  CHECK(found.id == id && found.stats.st_rank == 3);
  CHECK(findplayer("Kirk", &found) == -1);
  CHECK(findplayer("kirk' OR 1 --", &found) == -1);

  CHECK(checkpassword(id, "enterprise"));
  CHECK(!checkpassword(id, "Enterprise"));
  CHECK(!checkpassword(id, "enterpris"));
  CHECK(!checkpassword(id, "enterprise1"));	/* crypt used only 8 */
  CHECK(!checkpassword(id, ""));
  CHECK(!checkpassword(id + 1, "enterprise"));
  CHECK(!checkpassword(-1, "enterprise"));

  /* salted, so the same password does not look the same */
  strcpy(first, query("SELECT password FROM players WHERE name = 'kirk'"));
  CHECK(strncmp(first, "$argon2id$v=19$m=19456,t=2,p=1$", 31) == 0);
  kirk = make("spock", 0);
  spock = newplayer(&kirk, "enterprise");
  CHECK(spock > id && checkpassword(spock, "enterprise"));
  CHECK(strcmp(first,
	       query("SELECT password FROM players WHERE name = 'spock'")));

  CHECK(setpassword(id, "0123456789abcdefgh"));
  CHECK(!checkpassword(id, "enterprise"));
  CHECK(checkpassword(id, "0123456789abcde"));	/* all that a login sends */
  CHECK(!checkpassword(id, "0123456789abcd"));
  CHECK(checkpassword(spock, "enterprise"));
  CHECK(!setpassword(1000, "x"));
}

static void test_stats(void)
{
  static struct player player;
  struct statentry found;

  player.p_pos = findplayer("kirk", &found);
  player.p_stats = found.stats;
  player.p_stats.st_rank = 7;
  savestats_of(&player);
  CHECK(findplayer("kirk", &found) == player.p_pos);
  CHECK(found.stats.st_rank == 7);
  CHECK(checkpassword(player.p_pos, "0123456789abcde"));
  CHECK(findplayer("spock", &found) > 0 && found.stats.st_rank == 0);
  player.p_pos = -1;
  savestats_of(&player);
}

/* what the tools do */
static void test_lists(void)
{
  struct statentry *list, new[3], found;
  int kirk = findplayer("kirk", &found), spock = findplayer("spock", &found);

  CHECK(loadplayers(&list) == 2);
  CHECK(strcmp(list[0].name, "kirk") == 0 && list[0].id == kirk);
  CHECK(strcmp(list[1].name, "spock") == 0 && list[1].id == spock);

  CHECK(copyplayers("test_db.copy"));

  /* by name: kirk is changed, spock removed, sulu added */
  new[0] = make("kirk", 1);
  new[1] = make("sulu", 2);
  CHECK(saveplayers(new, 2));
  CHECK(findplayer("kirk", &found) == kirk && found.stats.st_rank == 1);
  CHECK(checkpassword(kirk, "0123456789abcde"));
  CHECK(findplayer("spock", &found) == -1);
  CHECK(findplayer("sulu", &found) > spock);
  CHECK(!checkpassword(found.id, "") && !checkpassword(found.id, "x"));

  /* a mistake changes nothing */
  new[0] = make("scotty", 1);
  new[1] = make("chekov", 1);
  new[2] = make("scotty", 2);
  CHECK(!saveplayers(new, 3));
  CHECK(findplayer("scotty", &found) == -1);
  CHECK(findplayer("sulu", &found) > spock);

  /* by id: renamed, to the name of one removed */
  new[0] = make("sulu", 5);
  new[0].id = kirk;
  CHECK(saveplayers(new, 1));
  CHECK(findplayer("sulu", &found) == kirk && found.stats.st_rank == 5);
  CHECK(checkpassword(kirk, "0123456789abcde"));
  CHECK(findplayer("kirk", &found) == -1);
  free(list);

  /* the copy is a database too, with passwords */
  strcpy(PlayerFile, "test_db.copy");
  CHECK(loadplayers(&list) == 2);
  CHECK(checkpassword(spock, "enterprise"));
  free(list);
  strcpy(PlayerFile, "test_db.tmp");

  CHECK(saveplayers(NULL, 0));
  CHECK(loadplayers(&list) == 0);
  free(list);
}

/* statistics of another size are not misread */
static void test_other_build(void)
{
  struct statentry uhura = make("uhura", 0), found, *list;

  CHECK(newplayer(&uhura, "x") > 0);
  query("UPDATE players SET stats = zeroblob(7)");
  CHECK(findplayer("uhura", &found) == -1);
  CHECK(newplayer(&uhura, "y") == NEWPLAYER_EXISTS);
  CHECK(loadplayers(&list) == -1);
}

int main(void)
{
  strcpy(PlayerFile, "test_db.tmp");
  unlink("test_db.tmp");
  unlink("test_db.copy");
  test_passwords();
  test_stats();
  test_lists();
  test_other_build();
  unlink("test_db.tmp");
  unlink("test_db.copy");
  puts("db: ok");
  return 0;
}
