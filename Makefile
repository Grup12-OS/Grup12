CC = gcc
CFLAGS = -Wall -Wextra -pthread -g -Isrc -Isrc/common

PROGRAM = uretici_tuketici
SOURCES = $(wildcard src/*.c src/common/*.c)
HEADERS = $(wildcard src/*.h src/common/*.h)
OBJECTS = $(SOURCES:.c=.o)

all: $(PROGRAM)

$(PROGRAM): $(OBJECTS)
	$(CC) $(CFLAGS) -o $@ $(OBJECTS)

# baslik degisince struct'lar uyumsuz kalmasin diye butun dosyalar yeniden derlenir
%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c -o $@ $<

run: $(PROGRAM)
	./$(PROGRAM) configs/ornek.conf

deneyler: $(PROGRAM)
	bash scripts/deneyleri_calistir.sh

# ayri bir program uretir, boylece normal derlemenin .o dosyalariyla karismaz
tsan: $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) -fsanitize=thread -o $(PROGRAM)_tsan $(SOURCES)

clean:
	rm -f $(OBJECTS) $(PROGRAM) $(PROGRAM)_tsan

.PHONY: all run deneyler tsan clean
