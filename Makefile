OPTS=-std=c++20 -O3

client:
	g++ $(OPTS) client.cpp -o build/client

server:
	g++ $(OPTS) server.cpp -o build/server

all: client server