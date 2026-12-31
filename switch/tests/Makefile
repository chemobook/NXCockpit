# Tests for the Switch side that run on a computer: make -C switch/tests
run: unit protocol

unit: unit.cpp ../source/store.cpp ../source/*.hpp
	$(CXX) -std=gnu++17 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover -o $@ unit.cpp ../source/store.cpp
	./unit

protocol:
	$(MAKE) -C ../host
	python3 protocol.py ../host/swmon-host

clean:
	rm -f unit
.PHONY: run protocol clean
