OPTS=-std=c++23 -O3

client:
	g++ $(OPTS) client.cpp -o build/client

server:
	g++ $(OPTS) server.cpp -o build/server

all: client server