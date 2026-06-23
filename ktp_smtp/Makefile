# ktp_smtp/Makefile

CC = gcc
CFLAGS = -Wall -O2 -I../ktp_middleware/include
LDFLAGS = -L../ktp_middleware/lib -lktp -pthread -lm

all: smtp_client smtp_server

smtp_client: smtp_client.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

smtp_server: smtp_server.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

clean:
	rm -f smtp_client smtp_server
# ktp_smtp/Makefile

CC = gcc
CFLAGS = -Wall -O2 -I../ktp_middleware/include
LDFLAGS = -L../ktp_middleware/lib -lktp -pthread -lm

all: smtp_client smtp_server

smtp_client: smtp_client.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

smtp_server: smtp_server.c
	$(CC) $(CFLAGS) $< $(LDFLAGS) -o $@

clean:
	rm -f smtp_client smtp_server
