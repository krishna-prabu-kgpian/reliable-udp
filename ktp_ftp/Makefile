# ktp_ftp/Makefile

CC = gcc
CFLAGS = -Wall -O2 -I../ktp_middleware/include
LDFLAGS = -L../ktp_middleware/lib -lktp -pthread -lm

all: ftp_sender ftp_receiver

ftp_sender: ftp_sender.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

ftp_receiver: ftp_receiver.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

clean:
	rm -f ftp_sender ftp_receiver
# ktp_ftp/Makefile

CC = gcc
CFLAGS = -Wall -O2 -I../ktp_middleware/include
LDFLAGS = -L../ktp_middleware/lib -lktp -pthread -lm

all: ftp_sender ftp_receiver

ftp_sender: ftp_sender.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

ftp_receiver: ftp_receiver.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

clean:
	rm -f ftp_sender ftp_receiver
