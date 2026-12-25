# HTTP Server in C

A small HTTP/1.1 server built in C with POSIX sockets. The project is an educational implementation of the HTTP request/response cycle: it accepts TCP connections, parses request lines and headers, dispatches requests to route handlers, and constructs HTTP responses without a web framework.

The server listens on **port `8080`** and serves the pages in `public/`. It also accepts HTML form submissions and keeps them in memory while the process is running.

## Features

- IPv4 TCP server built with POSIX sockets (`socket`, `bind`, `listen`, `accept`, `recv`, and `send`).
- Parses the HTTP method, request path, version, headers, `Content-Length`, and request body.
- Supports `GET`, `POST`, and `HEAD`.
- Serves HTML pages and provides simple path-based routing.
- Handles URL-encoded HTML form submissions.
- Escapes submitted text before inserting it into HTML.
- Builds HTTP status lines and headers, calculates `Content-Length`, and sends the response.
- Handles each client connection sequentially and closes it after the response.
- Uses a two-second receive timeout for accepted client sockets.

## Project structure

```text
http-server-c/
├── http.c
├── public/
│   ├── index.html
│   ├── about.html
│   ├── 404.html
│   ├── success.html
│   ├── submissions.html
│   └── no-submissions.html
└── README.md
```

`http.c` contains the server, request parser, route handlers, response builder, and in-memory submission storage. The `public/` directory contains the HTML templates served or rendered by the handlers.

## Requirements

- A C compiler such as GCC or Clang.
- A POSIX-compatible environment (for example, Linux or macOS).
- Port `8080` available for the server to bind.

## Build and run

Run these commands from the project directory (the directory containing `http.c` and `public/`):

```bash
gcc -Wall -Wextra http.c -o server
./server
```

When the server starts successfully, it prints:

```text
Server listening on port 8080...
```

Keep this terminal running. The server uses relative paths such as `public/index.html`, so it should be launched from the project directory.

Open [http://localhost:8080](http://localhost:8080) in a browser to use the homepage.

To stop the server, press `Ctrl+C`.

## Routes

| Method | Path | Behaviour |
|---|---|---|
| `GET` | `/` | Serves the homepage and submission form. |
| `GET` | `/about` | Serves the about page. |
| `GET` | `/success` | Shows the most recent submission. If there are no submissions, serves the no-submissions page with a `404` status. |
| `GET` | `/submissions` | Shows all submissions, newest first. |
| `POST` | `/submit` | Reads and stores a form submission, then responds with `303 See Other` and `Location: /success`. |
| `POST` | `/echo` | Returns the received request body as plain text. |
| `HEAD` | Any supported or unknown path | Runs the corresponding GET handler but sends no response body. |

Unknown `GET` paths return the custom `public/404.html` page with a `404 Not Found` status. Unsupported methods return `405 Method Not Allowed` and an `Allow: GET, POST, HEAD` header. An unknown `POST` path returns `404 Not Found`.

## Submitting the form

The homepage contains a form with three required fields:

- `name`
- `email`
- `message`

The browser submits these fields to `POST /submit` using the `application/x-www-form-urlencoded` format. The server URL-decodes the values, checks that all three are present, stores the submission, and redirects the browser to `/success`.

The success page displays the latest submission. Visit `/submissions` to see the stored submissions.

Submissions are held in a fixed in-memory array with a maximum capacity of **100 entries**. They are not written to disk, so they are lost when the server stops.

## Testing with curl

With the server running, try the following commands in another terminal.

**Fetch the homepage:**

```bash
curl -i http://localhost:8080/
```

**Fetch the about page:**

```bash
curl -i http://localhost:8080/about
```

**Testing HEAD Requests:**

HEAD requests work like GET requests, but return only the response headers without the response body. This is useful for checking a resource's status code and headers without downloading its content.

```bash
curl -I http://localhost:8080/about
```

**Submit a form:**

```bash
curl -i -X POST http://localhost:8080/submit \
  -H "Content-Type: application/x-www-form-urlencoded" \
  --data-urlencode "name=Grace Hopper" \
  --data-urlencode "email=grace@example.com" \
  --data-urlencode "message=Hello from curl"
```

The server responds with `303 See Other` and a `Location: /success` header. Follow the redirect with `curl -L` to see the resulting page:

```bash
curl -i -L -X POST http://localhost:8080/submit \
  -H "Content-Type: application/x-www-form-urlencoded" \
  --data-urlencode "name=Grace Hopper" \
  --data-urlencode "email=grace@example.com" \
  --data-urlencode "message=Hello from curl"
```

**List submissions:**

```bash
curl -i http://localhost:8080/submissions
```

**Try the echo endpoint:**

```bash
curl -i -X POST http://localhost:8080/echo \
  -H "Content-Type: text/plain" \
  --data "Hello, server"
```

**Request a page that does not exist:**

```bash
curl -i http://localhost:8080/does-not-exist
```

**Inspect the raw request and response headers:**

```bash
curl -v http://localhost:8080/
```

## How it works

The server follows the usual TCP server lifecycle:

```text
socket()
   |
 bind()
   |
 listen()
   |
 accept()
   |
 receive request
   |
 parse request line, headers and body
   |
 dispatch by method
   |
 handle route
   |
 build HTTP response
   |
 send response
   |
 close client connection
```

At a high level:

1. **Create the listening socket.** The server creates an IPv4 TCP socket, enables `SO_REUSEADDR`, binds to `INADDR_ANY` on port `8080`, and starts listening.
2. **Accept a client.** The main loop calls `accept()` and logs the client's IP address and port.
3. **Read and parse the request.** It reads the request line, extracts the method, path, and HTTP version, then parses the headers. The `Content-Length` header is used to determine how many request-body bytes to receive.
4. **Dispatch the request.** `dispatch_request()` selects the `GET`, `POST`, or `HEAD` handler. Other methods are handled by the unsupported-method handler.
5. **Handle the route.** Route handlers read the relevant HTML file, process form data, or generate a response body.
6. **Build and send the response.** The response builder writes the status line, headers, blank-line separator, and body into one buffer. `send_all()` loops until all response bytes have been sent or an error occurs.
7. **Clean up.** The server frees request/response allocations and closes the client socket before accepting another connection.

## Form processing and HTML safety

For `POST /submit`, the server:

1. Checks the declared content length and rejects values outside the supported range.
2. Checks the content type when one is provided. The expected format is `application/x-www-form-urlencoded`.
3. Extracts the `name`, `email`, and `message` fields and URL-decodes their values (`+` becomes a space and percent-encoded bytes are decoded).
4. Rejects a submission if any required field is empty.
5. Stores the submission in memory.
6. Escapes HTML-sensitive characters such as `&`, `<`, `>`, double quotes, and apostrophes before inserting submitted values into the HTML templates.

The success and submissions pages use placeholders in their HTML templates. The server replaces those placeholders with the latest submission details or generated submission cards.

## Current constraints

This is a learning project, not a production-ready web server. The implementation has several deliberate limitations:

- **Sequential connections:** one client is handled at a time; there is no thread pool or asynchronous I/O.
- **Fixed port:** the port is currently hard-coded to `8080`.
- **Limited request parsing:** the initial request read uses a 4096-byte buffer, and the parser supports up to 32 headers.
- **Request body size:** `POST /submit` rejects declared content lengths above 65,536 bytes. The request fields themselves also have fixed-size buffers.
- **Form format:** form submissions are designed for URL-encoded data, not `multipart/form-data` or JSON.
- **In-memory storage:** at most 100 submissions are kept, and all are lost when the process exits.
- **Basic routing and content types:** routes are hard-coded, and MIME type detection covers HTML and plain text only.
- **No persistent connections:** each client connection is closed after one response.
- **No HTTPS/TLS:** traffic is not encrypted.
- **No production hardening:** there is no authentication, durable storage, comprehensive input validation, or production-grade request parsing.

These constraints keep the implementation focused on learning how TCP sockets, HTTP messages, routing, and response construction fit together.

## Learning goals

Working through this project provides practical experience with:

- TCP sockets and IPv4 addressing.
- Binding, listening, and accepting client connections.
- Reading and writing data through socket file descriptors.
- HTTP request lines, headers, methods, and bodies.
- Basic route dispatching.
- HTTP status codes and response headers.
- URL-encoded form data and percent-decoding.
- Building HTTP responses manually.
- Dynamic HTML template replacement and HTML escaping.
- Managing memory and connection lifecycles in C.
