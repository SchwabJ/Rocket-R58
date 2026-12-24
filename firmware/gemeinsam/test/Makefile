CFLAGS = -std=c11 -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion -g -fsanitize=address,undefined -I..
rr_test: rr_test.c ../rr_protokoll.c ../rr_protokoll.h ../rr_einst.h
	$(CC) $(CFLAGS) -o $@ rr_test.c ../rr_protokoll.c
	./rr_test
.PHONY: rr_test
