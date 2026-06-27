.PHONY: all clean

all: ftp_sender ftp_receiver

ftp_sender: ftp_sender.c ../ktp_middleware/lib/libktp.a
	gcc -std=c11 -Wall -Wextra -O2 -D_DEFAULT_SOURCE -I../ktp_middleware/include ftp_sender.c -L../ktp_middleware/lib -lktp -pthread -lm -o ftp_sender

ftp_receiver: ftp_receiver.c ../ktp_middleware/lib/libktp.a
	gcc -std=c11 -Wall -Wextra -O2 -D_DEFAULT_SOURCE -I../ktp_middleware/include ftp_receiver.c -L../ktp_middleware/lib -lktp -pthread -lm -o ftp_receiver

../ktp_middleware/lib/libktp.a:
	make -C ../ktp_middleware lib/libktp.a

clean:
	rm -f ftp_sender ftp_receiver