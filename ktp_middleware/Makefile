# Makefile for KTP Protocol Stack Middleware

CC = gcc
CFLAGS = -Wall -I./include -O2
LDFLAGS = -pthread -lm

all: lib/libktp.a bin/initksocket bin/test_sender bin/test_receiver

lib/libktp.a: lib/ksocket.o
	ar rcs $@ $<

lib/ksocket.o: lib/ksocket.c include/ksocket.h
	$(CC) $(CFLAGS) -c $< -o $@

bin/initksocket: src/initksocket.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	$(CC) $(CFLAGS) $< -L./lib -lktp $(LDFLAGS) -o $@

bin/test_sender: test/test_sender.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	$(CC) $(CFLAGS) $< -L./lib -lktp $(LDFLAGS) -o $@

bin/test_receiver: test/test_receiver.c include/ksocket.h lib/libktp.a
	mkdir -p bin
	$(CC) $(CFLAGS) $< -L./lib -lktp $(LDFLAGS) -o $@

clean:
	rm -f lib/*.o lib/*.a bin/*
