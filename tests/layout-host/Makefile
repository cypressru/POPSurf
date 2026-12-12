# Host build of litehtml plus a layout probe. Nothing here is for the
# Dreamcast: it exists so layout questions can be answered in under a second
# with exact numbers, instead of by uploading to hardware and squinting.
#
#   make && ./layouttest cell-height.html
LH   := ../../vendor/litehtml
TC   :=

CXXFLAGS := -std=c++17 -g -O1 -Wall \
            -I$(LH)/include -I$(LH)/include/litehtml -I$(LH)/src \
            -I$(LH)/src/gumbo/include -I$(LH)/src/gumbo/include/gumbo \
            
CFLAGS   := -std=c2x -g -O1 \
            -I$(LH)/src/gumbo/include -I$(LH)/src/gumbo/include/gumbo

SRCS   := $(wildcard $(LH)/src/*.cpp) main.cpp
CSRCS  := $(wildcard $(LH)/src/gumbo/*.c)
OBJS   := $(patsubst %.cpp,obj/%.o,$(notdir $(SRCS)))
COBJS  := $(patsubst %.c,obj/gumbo_%.o,$(notdir $(CSRCS)))

VPATH := $(LH)/src:$(LH)/src/gumbo:.

all: layouttest

obj:
	@mkdir -p obj


obj/%.o: %.cpp | obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

obj/gumbo_%.o: %.c | obj
	$(CC) $(CFLAGS) -c $< -o $@

layouttest: $(OBJS) $(COBJS)
	$(CXX) -o $@ $^

# memprobe: where a page's memory goes (memprobe.cpp). 32-bit, so pointers and
# std::string are the size they are on the SH4.
M32      := -m32
LH32OBJS := $(patsubst %.cpp,obj32/%.o,$(notdir $(wildcard $(LH)/src/*.cpp))) \
            $(patsubst %.c,obj32/gumbo_%.o,$(notdir $(CSRCS)))

obj32:
	@mkdir -p obj32

obj32/%.o: %.cpp | obj32
	$(CXX) $(M32) $(CXXFLAGS) -c $< -o $@

obj32/gumbo_%.o: %.c | obj32
	$(CC) $(M32) $(CFLAGS) -c $< -o $@

memprobe: obj32/memprobe.o $(LH32OBJS)
	$(CXX) $(M32) -o $@ $^ -Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=calloc

clean:
	-rm -rf obj obj32 layouttest memprobe

.PHONY: all clean
