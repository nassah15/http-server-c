# HTTP Server in C

A basic HTTP/1.1 server written in C using POSIX sockets.

I built this project to understand how a web server works at a lower level, particularly how TCP connections are created and accepted, how HTTP requests are received and parsed, and how HTTP responses are constructed and sent back to a client.

The server listens on port `8080` and handles HTTP requests without using a web framework or HTTP library.

## Features

* TCP server using POSIX sockets
* IPv4 networking
* Listens on port `8080`
* Accepts incoming client connections
* Reads and parses HTTP request lines
* Handles `GET` requests
* Basic path routing
* Constructs HTTP/1.1 responses manually
* Sends appropriate HTTP status codes
* Calculates and sends `Content-Length`
* Closes the connection after each response
* Logs incoming requests and client IP addresses
* Handles multiple clients sequentially
* Uses `SO_REUSEADDR` to allow the server address to be reused

## How it works

The server follows the basic lifecycle of a TCP server:

```text
socket()
   |
   v
bind()
   |
   v
listen()
   |
   v
accept()
   |
   v
read HTTP request
   |
   v
parse request
   |
   v
route request
   |
   v
construct HTTP response
   |
   v
write response
   |
   v
close connection
```

### Creating the server socket

The server first creates an IPv4 TCP socket using:

```c
socket(AF_INET, SOCK_STREAM, 0)
```

`AF_INET` specifies IPv4 and `SOCK_STREAM` creates a TCP socket.

The socket is configured with `SO_REUSEADDR` before being bound to port `8080` on all available network interfaces.

It then calls `listen()` to begin waiting for incoming TCP connections.

### Accepting connections

The server continuously waits for clients using `accept()`.

When a client connects, `accept()` creates a new file descriptor representing that individual client connection while the original server socket continues listening for future connections.

The server also prints the connecting client's IP address.

### Reading HTTP requests

Once a connection has been accepted, the server reads the incoming request into a buffer.

The first HTTP request line is parsed into three components:

```text
GET / HTTP/1.1
 |  |     |
 |  |     +---- HTTP version
 |  +---------- path
 +------------- method
```

These values are then passed to the request-routing logic.

## Routing

The server currently supports a single successful route:

```text
GET /
```

which returns:

```text
Hello, world!
```

Other requests result in an appropriate HTTP status response.

The server currently handles:

* `200 OK`
* `404 Not Found`
* `405 Method Not Allowed`
* `505 HTTP Version Not Supported`

For example:

```text
GET / HTTP/1.1
```

returns:

```text
HTTP/1.1 200 OK
Content-Type: text/plain
Content-Length: 14
Connection: close

Hello, world!
```

A request for an unknown path returns `404 Not Found`, while unsupported HTTP methods return `405 Method Not Allowed`.

## Building

Compile the server using:

```bash
gcc http.c -o s
```

Then run:

```bash
./s
```

The server will start listening on port `8080`:

```text
Server listening on port 8080...
```

## Testing

With the server running, open another terminal and send a request using `curl`:

```bash
curl http://localhost:8080/
```

The response should be:

```text
Hello, world!
```

An unknown path:

```bash
curl http://localhost:8080/test
```

will return:

```text
404 Page Not Found
```

The raw HTTP interaction can also be inspected using:

```bash
curl -v http://localhost:8080/
```

## What I learned

This project helped me understand several networking and HTTP concepts, including:

* Creating TCP sockets
* IPv4 socket addressing
* Network byte order
* Binding sockets to ports
* Listening for incoming connections
* Accepting client connections
* Reading and writing through socket file descriptors
* The relationship between TCP and HTTP
* The structure of an HTTP request
* HTTP methods, paths, and protocol versions
* HTTP status codes
* HTTP headers
* Constructing HTTP responses manually
* Basic request routing
* Sequential client handling
* Closing network connections correctly

Building the server without an HTTP framework made it clearer what happens underneath higher-level web servers and backend frameworks when a client sends an HTTP request.

## Limitations

This is an educational HTTP server and is not intended for production use.

Some notable limitations include:

* Clients are handled sequentially rather than concurrently.
* Only the `GET` method is supported.
* Only HTTP/1.1 requests are accepted.
* Routing is very limited.
* Request parsing only handles the request line.
* Request headers are not parsed individually.
* Request bodies are not supported.
* Responses are limited to plain text.
* Persistent HTTP connections are not supported.
* The server always closes the connection after responding.
* There is no TLS/HTTPS support.
* There are no production-level security protections or performance optimisations.

The goal of the project was to understand TCP sockets and the fundamentals of the HTTP request-response cycle rather than build a production-ready web server.
