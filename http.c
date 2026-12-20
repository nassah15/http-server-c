#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <string.h>  
#include <netinet/in.h>
#include <arpa/inet.h> 
#include <unistd.h>
#include <stdlib.h>
#include <strings.h>
#define MAX_HEADERS 32

typedef struct {
    char name[128];
    char value[512];
} HttpHeader;

typedef struct {
    char method[16];
    char path[256];
    char version[16];

    HttpHeader headers[MAX_HEADERS];
    int header_count;

    int content_length;
    char *body;

} HttpRequest;

typedef struct {
    char *status_line;
    HttpHeader headers[MAX_HEADERS];
    int header_count;
    char *body;
    size_t body_length;
    const char *content_type;
} HttpResponse;

int setup_server_socket(int port);
void route_request(const char *method, const char *path, const char *version, const char **statusline_ptr, const char **body_ptr);
const char *get_header(const HttpHeader *headers, int header_count, const char *name);

void set_status(
    HttpResponse *response,
    int status_code
);

void add_response_header(HttpResponse *response,
                         const char *name,
                         const char *value);
                         
char *build_response(HttpResponse *response, size_t *out_total_length);
int send_response(int client_fd, HttpResponse *response);
void dispatch_request(HttpRequest *request, HttpResponse *response);
void handle_get(HttpRequest *request, HttpResponse *response);
void handle_post(HttpRequest *request, HttpResponse *response);
void handle_head(HttpRequest *request, HttpResponse *response);
void handle_unsupported(HttpRequest *request, HttpResponse *response);
void set_response_body(HttpResponse *response, int status_code, const char *body);
char *read_file(const char *filepath, size_t *out_length);
static void set_file_response(HttpResponse *response, int status_code, const char *filepath);
const char *get_mime_type(const char *filepath);
int send_all(int client_fd, const char *buf, size_t len);
                    
int main()
{   
    int my_socket = setup_server_socket(8080);
    if (my_socket < 0) {
        return 1;
    }

    printf("Server listening on port 8080...\n");

    while (1) {
        
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(my_socket, (struct sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            perror("Accept failed");
            continue;
        }

        else {
           printf("Client IP: %s\n", inet_ntoa(client_addr.sin_addr));
           printf("Client Port: %hu\n", ntohs(client_addr.sin_port));

            // 2-second receive timeout
            struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
            setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        }

        // where to read request to
        char buffer[4096];
        
        // request is in client_fd's recieve buffer
        /* eg GET / HTTP/1.1
              Host: localhost:8080
        */
        ssize_t bytes_read = read(client_fd, buffer, sizeof(buffer) - 1);
        if (bytes_read <= 0) {
            close(client_fd);
            continue;
        }
        
        buffer[bytes_read] = '\0';
        printf("Received %zd bytes:\n", bytes_read);

        // end of request line eg GET / HTTP/1.1\r\n
        char *line_end = strstr(buffer, "\r\n");

        if (line_end == NULL) {
            close(client_fd);
            continue;
        }

        // Terminate the request line
        *line_end = '\0';

        printf("Request: %s\n", buffer);

        // http request struct
        HttpRequest request = {0};

        // Extract method, path and version
        if (sscanf(buffer, "%15s %255s %15s", request.method, request.path, request.version) != 3) {
            close(client_fd);
            continue;
        }

        /* Host: localhost\r\nUser-Agent: curl\r\n\r\n
           ^             
        */
        // Move to the beginning of the headers
        char *headers = line_end + 2;

        // Find the end of the headers
        char *headers_end = strstr(headers, "\r\n\r\n");

        if (headers_end == NULL) {
            close(client_fd);
            continue;
        }

        // Parse each header line
        char *line = headers;

        request.header_count = 0;

        while (line < headers_end) {
            char *next_line = strstr(line, "\r\n");

            if (next_line == NULL || next_line > headers_end) {
                break;
        }

            *next_line = '\0';

            // Find the colon separating header name and value
            char *colon = strchr(line, ':');

            if (colon == NULL || colon == line) {
                printf("Malformed HTTP header\n");
                close(client_fd);
                break;
            }

            *colon = '\0';

            char *name = line;
            char *value = colon + 1;

            // Skip whitespace before the value
            while (*value == ' ' || *value == '\t') {
                value++;
            }

            if (request.header_count >= MAX_HEADERS) {
                printf("Too many HTTP headers\n");
                close(client_fd);
                break;
            }

            // put headers inside struct
            // eg request.headers[0].name = Host
            snprintf(request.headers[request.header_count].name,
            sizeof(request.headers[request.header_count].name), "%s", name);

            snprintf(request.headers[request.header_count].value,
            sizeof(request.headers[request.header_count].value), "%s", value);

            printf("Header: %s\n", request.headers[request.header_count].name);
            printf("Value: %s\n", request.headers[request.header_count].value);

            request.header_count++;
            line = next_line + 2;
        }

        const char *request_content_length = get_header(
            request.headers,
            request.header_count,
            "Content-Length"
        );

        // converted to integer
        if (request_content_length != NULL) {
            request.content_length = atoi(request_content_length);
        }

        request.body = malloc(request.content_length + 1);
        // Point right past "\r\n\r\n"

        if (request.body == NULL) {
            close(client_fd);
            continue;
        }
        char *body_start = headers_end + 4;

        // Calculate how many body bytes were already captured in first read()
        int total_received = (buffer + bytes_read) - body_start;

        if (total_received < 0) {
            total_received = 0;
        }
        // if greater than body length, set to body length
        if (total_received > request.content_length) {
            total_received = request.content_length;
        }

        //  Copy initial body bytes into request_body
        if (total_received > 0) {
            memcpy(request.body, body_start, total_received);
        }

        while (total_received < request.content_length) {
            int bytes = recv(
            client_fd,
            request.body + total_received,
            request.content_length - total_received,
            0
        );

            if (bytes <= 0) {
                break;
            }

            total_received += bytes;
        }

        // terminate body
        request.body[total_received] = '\0';
        printf("Request body: %s\n", request.body);

        // response struct
        HttpResponse response = {0};


        // eg Hello world into response.body
        // build status_line eg HTTP/1.1 200 OK
        // copy body length if there or zero
        dispatch_request(&request, &response);
        printf("Status line: %s\n", response.status_line);

        const char *content_type = response.content_type ? response.content_type : "text/plain";
        // response.headers.name[0] = Content-Type
        // response.headers.value[0] = text/plain
        add_response_header(&response, "Content-Type", content_type);

        char response_content_length[32];

        snprintf(response_content_length, sizeof(response_content_length),
         "%zu", response.body_length);

        // response.headers.name[1] = Content-Length
        // response.headers.value[1] = 12
        add_response_header(&response, "Content-Length", response_content_length);

        // response.headers.name[2] = Connection
        // response.headers.value[2] = close
        add_response_header(&response, "Connection", "close");

        send_response(client_fd, &response);

        free(response.status_line);
        free(request.body);
        free(response.body);
        close(client_fd);
    }
    
    close(my_socket);
    return 0;

}

int setup_server_socket(int port){

    // creating endpoint
    // socket will use ipv4 with af_inet
    // use tcp with sock_stream
    // 0 means choose default protocol
    int my_socket = socket(AF_INET, SOCK_STREAM, 0); 

    if (my_socket < 0) {
        perror("Socket creation failed");
        return -1;
    }

    // Declare ipv4 structure
    struct sockaddr_in my_addr;

    // Clear the memory
    memset(&my_addr, 0, sizeof(my_addr));

    my_addr.sin_family = AF_INET; // Ipv4 address family
    // eg 0x1F90 8080 - most significant byte first
    my_addr.sin_port = htons(port); // Port (converted to network byte order)
    my_addr.sin_addr.s_addr = INADDR_ANY; // Listen on all available network interfaces

    // configuration for socket
    // Allow binding to a port that is currently in the TIME_WAIT state with SO_REUSEADDR
    int opt = 1;
    if (setsockopt(my_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt failed");
        close(my_socket);
        return -1;
    }

    // cast sockaddr_in to generic const struct sockaddr * as bind expects it
    // assign socket ip and port
    if (bind(my_socket, (struct sockaddr *)&my_addr, sizeof(my_addr)) < 0) {
        perror("Bind failed");
        close(my_socket);
        return -1;
    }

    // SOMAXCONN gives queue largest allowable capacity
    // SYN - received SYN and sent SYN-ACK
    // ESTABLISHED queue for completed handshakes where accept plucks from
    if (listen(my_socket, SOMAXCONN) < 0) {
        perror("Listen failed");
        close(my_socket);
        return -1;
    }

    return my_socket;
}

// search headers struct and return its value
// eg Host value "localhost:8080"
const char *get_header(const HttpHeader *headers, int header_count, const char *name)
{
    for (int i = 0; i < header_count; i++) {
        if (strcasecmp(headers[i].name, name) == 0) {
            return headers[i].value;
        }
    }

    return NULL;
}

void set_status(HttpResponse *response, int status_code) {

    const char *status_message;

    switch (status_code) {

        case 200:
            status_message = "OK";
            break;

        case 201:
            status_message = "Created";
            break;

        case 400:
            status_message = "Bad Request";
            break;

        case 404:
            status_message = "Not Found";
            break;

        case 500:
            status_message = "Internal Server Error";
            break;
        
        case 405:
            status_message = "Method Not Allowed";
            break;

        default:
            status_message = "Unknown Status";
            break;
    }

    char status_line[128];

    snprintf(
        status_line,
        sizeof(status_line),
        "HTTP/1.1 %d %s",
        status_code,
        status_message
    );

    // copy into response.status_line
    // eg HTTP/1.1 200 OK
    response->status_line = strdup(status_line);
}

// eg print into HttpResponse.headers.name[0] = Content-Type
// HttpResponse.headers.value[0] = text/plain
void add_response_header(HttpResponse *response,
                         const char *name,
                         const char *value) {

    int index = response->header_count;

    snprintf(response->headers[index].name,
             sizeof(response->headers[index].name),
             "%s", name);

    snprintf(response->headers[index].value,
             sizeof(response->headers[index].value),
             "%s", value);

    response->header_count++;
}

/*
1. Adds the status line.
2. Loops through the response headers.
3. Adds an empty line to separate headers from the body.
4. Adds the body.
*/
char *build_response(HttpResponse *response, size_t *out_total_length)
{

    const char *status = response->status_line ? response->status_line : "HTTP/1.1 500 Internal Server Error";
    const char *content_type = response->content_type ? response->content_type : "text/plain";
    size_t content_len = response->body_length;
    size_t wire_body_len = (response->body != NULL) ? response->body_length : 0;

    char headers[2048];
    int header_len = snprintf(
        headers,
        sizeof(headers),
        "%s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n",
        status,
        content_type,
        content_len
    );

    /*
        headers after snprintf
        HTTP/1.1 200 OK\r\n
        Content-Type: text/plain\r\n
        Content-Length: 12\r\n
        Connection: close\r\n
    */

    if (header_len < 0 || (size_t)header_len >= sizeof(headers)) {
        return NULL;
    }

    size_t total_len = (size_t)header_len + wire_body_len;
    char *wire = malloc(total_len);
    if (wire == NULL) {
        return NULL;
    }

    memcpy(wire, headers, (size_t)header_len);
    if (wire_body_len > 0 && response->body != NULL) {
        memcpy(wire + header_len, response->body, wire_body_len);
    }

    /*
        After copying headers and body to wire

        How client reads it
        HTTP/1.1 200 OK
        Content-Type: text/plain

        Hello, World!
    */

    if (out_total_length != NULL) {
        *out_total_length = total_len;
    }
    return wire;
}

int send_all(int client_fd, const char *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(client_fd, buf + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

int send_response(int client_fd, HttpResponse *response) {
    // total going out
    size_t total_len = 0;
    char *wire = build_response(response, &total_len);
    if (wire == NULL) {
        return -1;
    }

    int rc = send_all(client_fd, wire, total_len);
    free(wire);
    return rc;
}

void dispatch_request(HttpRequest *request, HttpResponse *response)
{
    if (strcmp(request->method, "GET") == 0) {
        handle_get(request, response);
    }
    else if (strcmp(request->method, "POST") == 0) {
        handle_post(request, response);
    }
    else if (strcmp(request->method, "HEAD") == 0) {
        handle_head(request, response);
    }
    else {
        handle_unsupported(request, response);
    }
}

void set_response_body(HttpResponse *response, int status_code, const char *body)
{
    set_status(response, status_code);
    response->body = strdup(body);
    response->body_length = response->body ? strlen(response->body) : 0;
}

char *read_file(const char *filepath, size_t *out_length)
{
    FILE *file = fopen(filepath, "rb");
    if (file == NULL) {
        return NULL;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }

    long size = ftell(file);
    if (size < 0) {
        fclose(file);
        return NULL;
    }
    rewind(file);

    char *buffer = malloc((size_t)size + 1);
    if (buffer == NULL) {
        fclose(file);
        return NULL;
    }

    size_t bytes_read = fread(buffer, 1, (size_t)size, file);
    fclose(file);

    if (bytes_read != (size_t)size) {
        free(buffer);
        return NULL;
    }

    buffer[bytes_read] = '\0';
    if (out_length != NULL) {
        *out_length = bytes_read;
    }

    return buffer;
}

const char *get_mime_type(const char *filepath)
{
    if (filepath == NULL) {
        return "application/octet-stream";
    }

    const char *dot = strrchr(filepath, '.');
    if (dot == NULL) {
        return "application/octet-stream";
    }

    if (strcmp(dot, ".html") == 0 || strcmp(dot, ".htm") == 0) {
        return "text/html";
    }
    if (strcmp(dot, ".css") == 0) {
        return "text/css";
    }
    if (strcmp(dot, ".png") == 0) {
        return "image/png";
    }
    if (strcmp(dot, ".jpg") == 0 || strcmp(dot, ".jpeg") == 0) {
        return "image/jpeg";
    }
    if (strcmp(dot, ".txt") == 0) {
        return "text/plain";
    }

    return "application/octet-stream";
}

static void set_file_response(HttpResponse *response, int status_code, const char *filepath)
{
    // total going out
    size_t len = 0;
    char *content = read_file(filepath, &len);

    if (content != NULL) {
        // eg HTTP/1.1 200 OK
        set_status(response, status_code);
        response->body = content;
        response->body_length = len;
        response->content_type = get_mime_type(filepath);
        return;
    }

    size_t fallback_len = 0;
    char *fallback = read_file("public/404.html", &fallback_len);
    set_status(response, 404);
    response->content_type = "text/html";

    if (fallback != NULL) {
        response->body = fallback;
        response->body_length = fallback_len;
    } else {
        response->body = strdup("<h1>404 Not Found</h1>");
        response->body_length = response->body ? strlen(response->body) : 0;
    }
}

void handle_get(HttpRequest *request, HttpResponse *response)
{
    if (strcmp(request->path, "/") == 0) {
        set_file_response(response, 200, "public/index.html");
    } 
    else if (strcmp(request->path, "/about") == 0) {
        set_file_response(response, 200, "public/about.html");
    } 
    else if (strcmp(request->path, "/style.css") == 0) {
        set_file_response(response, 200, "public/style.css");
    }
    else if (strcmp(request->path, "/cows.png") == 0) {
        set_file_response(response, 200, "public/cows.png");
    } 
    else if (strcmp(request->path, "/car.jpg") == 0) {
        set_file_response(response, 200, "public/car.jpg");
    }
    else {
        set_file_response(response, 404, "public/404.html");
    }
}

void handle_post(HttpRequest *request, HttpResponse *response)
{
    if (strcmp(request->path, "/echo") != 0) {
        set_response_body(response, 404, "Not Found\n");
        return;
    }

    // HTTP/1.1 200 OK
    set_status(response, 200);
    
    if (request->body != NULL && request->content_length > 0) {
        asprintf(&response->body, "%s\n", request->body);
    }

    else {
        response->body = strdup("No data received\n");
    }

    if (response->body != NULL) {
        response->body_length = strlen(response->body);
    }
}

void handle_head(HttpRequest *request, HttpResponse *response)
{
    handle_get(request, response);
    free(response->body);
    response->body = NULL;
}

void handle_unsupported(HttpRequest *request, HttpResponse *response)
{
    set_response_body(response, 405, "Method Not Allowed\n");
    add_response_header(response, "Allow", "GET, POST, HEAD");
}
