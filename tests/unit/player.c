/* A player for testing a server on this computer: joins as a guest, flies
   and fires, and checks what the server sends.

     player <port> <team 0-3> <seconds> <how to leave: quit, close or crash>

   With "practice" instead it asks for a practice robot, and then quits.

   More arguments are a name and a password, to join as that player instead of
   as a guest, and then a new password to change to.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include "config.h"
#include "defs.h"
#include "struct.h"
#include "packets.h"

static int sock, me = -1, team, accepted, picked, alive, seen_alive;
static int torps, phasers, planets, others, messages, bytes;
static int updates, last_x, last_y, first_x, first_y, longest_gap;
static double last_update, joined;
static char ready[256];

static double now(void)
{
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return tv.tv_sec + tv.tv_usec / 1e6;
}

static void fail(const char *why)
{
  printf("player: FAILED: %s (%s)\n", why, strerror(errno));
  exit(1);
}

static void put(const void *packet, int size)
{
  if (send(sock, packet, size, 0) != size) fail("send");
}

/* the packets that are only a type and one value */
static void command(int type, int value)
{
  char packet[4] = { 0 };
  packet[0] = (char) type;
  packet[1] = (char) value;
  put(packet, sizeof(packet));
}

static int size_of(int type)
{
  switch (type) {
  case SP_MESSAGE: return sizeof(struct mesg_spacket);
  case SP_PLAYER_INFO: return sizeof(struct plyr_info_spacket);
  case SP_KILLS: return sizeof(struct kills_spacket);
  case SP_PLAYER: return sizeof(struct player_spacket);
  case SP_TORP_INFO: return sizeof(struct torp_info_spacket);
  case SP_TORP: return sizeof(struct torp_spacket);
  case SP_PHASER: return sizeof(struct phaser_spacket);
  case SP_PLASMA_INFO: return sizeof(struct plasma_info_spacket);
  case SP_PLASMA: return sizeof(struct plasma_spacket);
  case SP_WARNING: return sizeof(struct warning_spacket);
  case SP_MOTD: return sizeof(struct motd_spacket);
  case SP_YOU: return sizeof(struct you_spacket);
  case SP_QUEUE: return sizeof(struct queue_spacket);
  case SP_STATUS: return sizeof(struct status_spacket);
  case SP_PLANET: return sizeof(struct planet_spacket);
  case SP_PICKOK: return sizeof(struct pickok_spacket);
  case SP_LOGIN: return sizeof(struct login_spacket);
  case SP_FLAGS: return sizeof(struct flags_spacket);
  case SP_MASK: return sizeof(struct mask_spacket);
  case SP_PSTATUS: return sizeof(struct pstatus_spacket);
  case SP_BADVERSION: return sizeof(struct badversion_spacket);
  case SP_HOSTILE: return sizeof(struct hostile_spacket);
  case SP_STATS: return sizeof(struct stats_spacket);
  case SP_PL_LOGIN: return sizeof(struct plyr_login_spacket);
  case SP_RESERVED: return sizeof(struct reserved_spacket);
  case SP_PLANET_LOC: return sizeof(struct planet_loc_spacket);
  }
  return 0;
}

static void handle(const char *p)
{
  switch (*p) {
  case SP_YOU:
    if (me < 0) printf("player: given slot %d\n", ((struct you_spacket *) p)->pnum);
    me = ((struct you_spacket *) p)->pnum;
    break;
  case SP_BADVERSION: fail("the server refused us");
  case SP_LOGIN:
    if (!((struct login_spacket *) p)->accept) fail("login refused");
    accepted = 1;
    break;
  case SP_PICKOK:
    if (!((struct pickok_spacket *) p)->state) fail("ship refused");
    picked = 1;
    break;
  case SP_PSTATUS:
    if (((struct pstatus_spacket *) p)->pnum == me) {
      alive = ((struct pstatus_spacket *) p)->status == PALIVE;
      if (alive) seen_alive = 1;
    }
    break;
  case SP_PLAYER: {
    struct player_spacket *player = (struct player_spacket *) p;
    if (player->pnum != me) {
      others++;
      break;
    }
    last_x = ntohl(player->x);
    last_y = ntohl(player->y);
    if (picked) {
      double t = now();
      if (updates == 0) first_x = last_x, first_y = last_y, joined = t;
      else if ((t - last_update) * 1000 > longest_gap)
        longest_gap = (int) ((t - last_update) * 1000);
      last_update = t;
      updates++;
    }
    break;
  }
  case SP_TORP_INFO: torps++; break;
  case SP_PHASER: phasers++; break;
  case SP_PLANET_LOC: planets++; break;
  case SP_MESSAGE: messages++; break;
  case SP_WARNING: if (!seen_alive) printf("player: warning: %.80s\n", p + 4); break;
  }
}

/* handle what arrives in the next so many seconds; 0 if the server closed */
static int listen_for(double seconds)
{
  static char buf[65536];
  static int used;
  double end = now() + seconds;

  for (;;) {
    double left = end - now();
    struct timeval timeout;
    fd_set fds;
    int n, at = 0;

    if (left <= 0) return 1;
    timeout.tv_sec = (long) left;
    timeout.tv_usec = (long) ((left - (long) left) * 1e6);
    FD_ZERO(&fds);
    FD_SET(sock, &fds);
    if (select(sock + 1, &fds, NULL, NULL, &timeout) <= 0) continue;
    n = recv(sock, buf + used, sizeof(buf) - used, 0);
    if (n <= 0) return 0;
    bytes += n;
    used += n;
    while (at < used) {
      int size = size_of(buf[at]);
      if (size == 0) {
        printf("player: packet of unknown type %d\n", buf[at]);
        exit(1);
      }
      if (at + size > used) break;
      handle(buf + at);
      at += size;
    }
    memmove(buf, buf + at, used - at);
    used -= at;
  }
}

static void wait_until(const int *flag, const char *what)
{
  double start = now();
  while (!*flag) {
    if (!listen_for(0.1)) fail("the server closed the connection");
    if (now() - start > 20) fail(what);
  }
  printf("player: %s after %.2f s\n", what, now() - start);
}

int main(int argc, char **argv)
{
  struct sockaddr_in addr = { 0 };
  struct socket_cpacket hello = { 0 };
  struct login_cpacket login = { 0 };
  struct outfit_cpacket outfit = { 0 };
  struct updates_cpacket rate = { 0 };
  double end, start;
  int have_slot = 0, turn = 0, practice;

  if (argc < 5 || argc == 6 || argc > 8) return 2;
  setvbuf(stdout, NULL, _IONBF, 0);
  team = atoi(argv[2]);
  sock = socket(AF_INET, SOCK_STREAM, 0);
  addr.sin_family = AF_INET;
  addr.sin_port = htons((u_short) atoi(argv[1]));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(sock, (struct sockaddr *) &addr, sizeof(addr)) != 0)
    fail("connect");

  hello.type = CP_SOCKET;
  hello.version = SOCKVERSION;
  hello.udp_version = UDPVERSION;
  put(&hello, sizeof(hello));
  start = now();
  while (me < 0) {
    if (!listen_for(0.1)) fail("closed before we had a slot");
    if (now() - start > 30) fail("no slot");
  }
  have_slot = 1;
  wait_until(&have_slot, "in a slot");

  login.type = CP_LOGIN;
  snprintf(login.name, NAME_LEN, "%s", argc > 5 ? argv[5] : "guest");
  snprintf(login.password, NAME_LEN, "%s", argc > 6 ? argv[6] : "");
  strcpy(login.login, "tester");
  put(&login, sizeof(login));
  wait_until(&accepted, "logged in");

  outfit.type = CP_OUTFIT;
  outfit.team = (char) team;
  outfit.ship = CRUISER;
  put(&outfit, sizeof(outfit));
  wait_until(&picked, "ship accepted");
  wait_until(&seen_alive, "alive");

  rate.type = CP_UPDATES;
  rate.usecs = htonl(100000);   /* ten a second */
  put(&rate, sizeof(rate));
  command(CP_SPEED, 5);
  practice = strcmp(argv[4], "practice") == 0;
  if (practice) command(CP_PRACTR, 0);
  if (argc > 7) {
    struct mesg_cpacket message = { 0 };
    message.type = CP_MESSAGE;
    message.group = MINDIV;
    message.indiv = (char) me;
    snprintf(message.mesg, sizeof(message.mesg), "PASSWORD %s %s", argv[7],
             argv[7]);
    put(&message, sizeof(message));
  }
  end = now() + atof(argv[3]);
  while (now() < end && alive) {
    command(CP_DIRECTION, turn * 8);
    command(CP_TORP, turn * 8 + 64);
    if (turn % 4 == 0) command(CP_PHASER, turn * 8);
    command(CP_SHIELD, turn / 8 % 2);
    turn = (turn + 1) % 32;
    if (!listen_for(0.5)) fail("the server closed the connection");
  }
  printf("player: slot %d: %d updates in %.1f s (%.2f a second, longest gap "
         "%d ms), moved from %d,%d to %d,%d; %d torpedo, %d phaser, "
         "%d other player packets; %d planets, %d messages, %d bytes%s\n",
         me, updates, last_update - joined,
         (updates - 1) / (last_update - joined), longest_gap, first_x, first_y,
         last_x, last_y, torps, phasers, others, planets, messages, bytes,
         alive ? "" : "; destroyed");
  if (planets < MAXPLANETS) fail("planets are missing");
  if (torps == 0 || phasers == 0) fail("nothing was fired");
  if (first_x == last_x && first_y == last_y) fail("we did not move");
  if (practice && others < 50) fail("no practice robot came");

  if (strcmp(argv[4], "crash") == 0) _exit(3);
  if (practice || strcmp(argv[4], "quit") == 0) {
    start = now();
    command(CP_QUIT, 0);
    while (alive && now() - start < 30)
      if (!listen_for(0.1)) break;
    printf("player: ship gone %.1f s after we asked to quit\n", now() - start);
    if (argc > 5) listen_for(15); /* until its torpedoes end, and it is saved */
    command(CP_BYE, 0);
  }
  close(sock);
  return 0;
}
