# Builds the swmon network code for a computer with fake console data (for testing the page).
swmon-host: ../source/server.cpp ../source/store.cpp ../source/uv.cpp ../source/unlock.cpp ../source/mdns.cpp platform_host.cpp ../source/*.hpp
	$(CXX) -std=gnu++17 -O1 -Wall -Wextra -o $@ ../source/server.cpp ../source/store.cpp ../source/uv.cpp ../source/unlock.cpp ../source/mdns.cpp platform_host.cpp
clean:
	rm -f swmon-host
