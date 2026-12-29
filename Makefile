CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
PYTHON ?= python3
LIB := $(DESTDIR)/usr/local/lib/zjuNetSB
ETC := $(DESTDIR)/etc

.PHONY: all py c test test-py test-c install install-py install-c clean
all: py c
py:
	$(PYTHON) -m py_compile src/tunnel.py
c: build/tunnel-c
build/tunnel-c: src/tunnel.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) -o $@
build/mock-c: tests/test_control.c src/tunnel.c
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(LDFLAGS) -o $@
test: test-py test-c
test-py: py
	bash -n scripts/zjuNetSB
	sh -n scripts/90-zjuNetSB
	$(PYTHON) -B tests/test_control.py py
test-c: c build/mock-c
	bash -n scripts/zjuNetSB
	sh -n scripts/90-zjuNetSB
	$(PYTHON) -B tests/test_control.py c

install: install-py
install-py: py
install-c: c
install-py install-c:
	install -d -m 755 "$(LIB)"
	install -m 755 scripts/zjuNetSB "$(LIB)/zjuNetSB"
	install -m 755 $(if $(filter install-c,$@),build/tunnel-c,src/tunnel.py) "$(LIB)/"
	install -Dm 755 scripts/90-zjuNetSB "$(ETC)/ppp/ip-up.d/90-zjuNetSB"
	install -Dm 644 systemd/zjuNetSB.service "$(ETC)/systemd/system/zjuNetSB.service"
	install -d -m 700 "$(ETC)/zjuNetSB"
	install -m 600 .env.example "$(ETC)/zjuNetSB/.env.example"
	printf '%s\n' '$(patsubst install-%,%,$@)' > "$(LIB)/backend"
clean:
	rm -rf build src/__pycache__ tests/__pycache__
