# make M5GFX=path/to/M5GFX ARDUINOJSON=path/to/ArduinoJson   (needs SDL2 headers)
M5GFX ?= ../.pio/libdeps/cardputer-adv/M5GFX
ARDUINOJSON ?= ../.pio/libdeps/cardputer-adv/ArduinoJson
FLAGS = -O1 -I$(M5GFX)/src -I$(ARDUINOJSON)/src $(shell sdl2-config --cflags)
SRC = $(shell find $(M5GFX)/src -name '*.cpp' -o -name '*.c')
OBJ = $(SRC:$(M5GFX)/src/%=build/gfx/%.o)
sim: sim.cpp ../src/app.cpp ../src/link.cpp ../src/*.h $(OBJ)
	$(CXX) -std=c++17 -Wall $(FLAGS) sim.cpp ../src/app.cpp ../src/link.cpp $(OBJ) -o $@ $(shell sdl2-config --libs) -lpthread
build/gfx/%.cpp.o: $(M5GFX)/src/%.cpp
	@mkdir -p $(@D)
	@$(CXX) -std=c++17 $(FLAGS) -c $< -o $@
build/gfx/%.c.o: $(M5GFX)/src/%.c
	@mkdir -p $(@D)
	@$(CC) $(FLAGS) -c $< -o $@
