#include <stdio.h>
#include <string.h>
#include "defs.h"
#include "struct.h"
#include "data.h"
#include "proto.h"

static const char* check(const char* s)
{
	if (strlen(s) < NAME_LEN)
		return s;
	else
		return NULL;
}

int main(int argc, const char** argv)
{
	struct statentry player;
	const char* name;
	const char* password;
	int id;
	
	if (argc != 3) {
		fprintf(stderr, "usage: %s player password\n",
			argv[0]);
		return 1;
	}
	name = check(argv[1]);
	password = check(argv[2]);
	if (name == NULL || password == NULL) {
		fprintf(stderr, "%s: player name and password can be "
			"at most %d characters\n", argv[0], NAME_LEN-1);
		return 1;
	}
	getpath();
	id = findplayer(name, &player);
	if (id < 0) {
		printf("%s not found in database\n", name);
		return 1;
	}
	if (!setpassword(id, password)) {
		fprintf(stderr, "%s: password for %s not changed\n",
			argv[0], name);
		return 1;
	}
	printf("password for %s changed\n", name);
	return 0;
}
