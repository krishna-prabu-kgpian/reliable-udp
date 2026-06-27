.PHONY: all clean

all: smtp_client smtp_server

smtp_client: smtp_client.c ../ktp_middleware/lib/libktp.a
	gcc -std=c11 -Wall -Wextra -O2 -D_DEFAULT_SOURCE -I../ktp_middleware/include smtp_client.c -L../ktp_middleware/lib -lktp -pthread -lm -o smtp_client

smtp_server: smtp_server.c ../ktp_middleware/lib/libktp.a
	gcc -std=c11 -Wall -Wextra -O2 -D_DEFAULT_SOURCE -I../ktp_middleware/include smtp_server.c -L../ktp_middleware/lib -lktp -pthread -lm -o smtp_server

../ktp_middleware/lib/libktp.a:
	make -C ../ktp_middleware lib/libktp.a

clean:
	rm -f smtp_client smtp_server mailbox_*.txt