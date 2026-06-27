.PHONY: all middleware ftp smtp clean test

all: middleware ftp smtp

middleware:
	$(MAKE) -C ktp_middleware all

ftp: middleware
	$(MAKE) -C ktp_ftp all

smtp: middleware
	$(MAKE) -C ktp_smtp all

clean:
	$(MAKE) -C ktp_middleware clean
	$(MAKE) -C ktp_ftp clean
	$(MAKE) -C ktp_smtp clean
	rm -rf test_output

test: all
	bash tests/run_smoke_tests.sh
