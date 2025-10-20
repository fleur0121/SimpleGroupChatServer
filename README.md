# Simple Group Chat Server & Fuzzing Clients

A multi-threaded group chat system implemented in C.  
The project consists of a **server** that relays messages between multiple clients and **fuzzing clients** that automatically generate and send randomized chat messages.

## Overview

- The **server** handles multiple clients via TCP sockets (`AF_INET`) and relays every received message to all connected clients — including the sender.
- Maintains **global message ordering** so all clients receive messages in the same order.
- Implements a **two-phase commit protocol** to coordinate graceful termination between server and clients.
- The **clients** act as custom fuzzers — generating random messages using `getentropy()` and logging all messages received from the server.

## Features

- Multi-threaded TCP server with synchronized message broadcasting
- Custom binary **message protocol** with type bytes (`0`: normal, `1`: termination)
- Two-phase commit mechanism for safe shutdown
- Concurrent send/receive in each client thread
- Log output with sender IP, port, and message in hex

## Tech Stack

C · POSIX Sockets (`AF_INET`, `bind`, `listen`, `accept`, `recv`, `send`) · `pthread` · CMake

## Purpose

Built to explore socket programming, message synchronization, and concurrent systems behavior in low-level C.
