.PHONY: all clean

all: lib/libktp.a bin/initksocket bin/test_sender bin/test_receiver

lib/libktp.a: lib/ksocket.o
	ar rcs lib/libktp.a lib/ksocket.o

lib/ksocket.o: lib/ksocket.c include/ksocket.h
	mkdir -p lib
	gcc -Wall -Wextra -D_DEFAULT_SOURCE -I./include -c lib/ksocket.c -o lib/ksocket.o

bin/initksocket: src/initksocket.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	gcc -Wall -Wextra -D_DEFAULT_SOURCE -I./include src/initksocket.c -L./lib -lktp -pthread -lm -o bin/initksocket

bin/test_sender: test/test_sender.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	gcc -Wall -Wextra -D_DEFAULT_SOURCE -I./include test/test_sender.c -L./lib -lktp -pthread -lm -o bin/test_sender

bin/test_receiver: test/test_receiver.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	gcc -Wall -Wextra -D_DEFAULT_SOURCE -I./include test/test_receiver.c -L./lib -lktp -pthread -lm -o bin/test_receiver

clean:
	rm -f lib/*.o lib/*.a bin/*
