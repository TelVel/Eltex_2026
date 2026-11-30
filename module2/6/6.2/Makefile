CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -D_GNU_SOURCE

TARGET = loglist
LIB = libloglist.so
TEST = test_loglist

.PHONY: all clean test

all: $(TARGET)

$(LIB): loglistfunc.c loglist.h
	$(CC) $(CFLAGS) -fPIC -shared -o $@ loglistfunc.c

$(TARGET): loglist.c loglist.h $(LIB)
	$(CC) $(CFLAGS) -o $@ loglist.c -L. -lloglist -Wl,-rpath,'$$ORIGIN'

$(TEST): test_loglist.c loglist.h $(LIB)
	$(CC) $(CFLAGS) -o $@ test_loglist.c -L. -lloglist -Wl,-rpath,'$$ORIGIN'

test: $(TEST)
	./$(TEST)

clean:
	rm -f $(LIB) $(TARGET) $(TEST)
