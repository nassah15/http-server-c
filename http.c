#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <string.h>  
#include <netinet/in.h>
#include <arpa/inet.h> 
#include <unistd.h>
#include <stdlib.h>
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

int setup_server_socket(int port);
void route_request(const char *method, const char *path, const char *version, const char **statusline_ptr, const char **body_ptr);
const char *get_header(const HttpHeader *headers, int header_count, const char *name);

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
        }

        // where to read request to
        char buffer[4096];
        
        // request is in client_fd's recieve buffer
        /* eg GET / HTTP/1.1
              Host: localhost:8080
        */
        ssize_t bytes_read = read(client_fd, buffer, sizeof(buffer) - 1);
        // this is how i know how many were read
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

        const char *content_length = get_header(
            request.headers,
            request.header_count,
            "Content-Length"
        );

        // converted to integer
        if (content_length != NULL) {
            request.content_length = atoi(content_length);
        }

        request.body = malloc(request.content_length + 1);
        // Point right past "\r\n\r\n"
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

        if (request.body == NULL) {
            close(client_fd);
            continue;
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

        free(request.body);

        // eg  "HTTP/1.1 200 OK" later
        const char *status_line = NULL;
        // eg "Hello, world!\n" later
        const char *body = NULL;
        route_request(request.method, request.path, request.version, &status_line, &body);

        size_t body_len = strlen(body);
        char response[512];
        snprintf(response, sizeof(response),
                 "%s\r\n"                             // HTTP/1.1 200 OK
                 "Content-Type: text/plain\r\n"       // Content-Type: text/plain
                 "Content-Length: %zu\r\n"            // Content-Length: 14
                 "Connection: close\r\n"              // Connection: close
                 "\r\n"
                 "%s",                                // Hello, world!
                 status_line, body_len, body);
        
        write(client_fd, response, strlen(response));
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
    if (listen(my_socket, SOMAXCONN) < 0) {
        perror("Listen failed");
        close(my_socket);
        return -1;
    }

    return my_socket;
}

void route_request(const char *method, const char *path, const char *version, const char **status_line_ptr, const char **body_ptr){
        
    if (strcmp(method, "GET") != 0) {
        *status_line_ptr = "HTTP/1.1 405 Method Not Allowed";
        *body_ptr = "405 Method Not Allowed\n";
    }
        
    else if (strcmp(version, "HTTP/1.1") != 0) {
        *status_line_ptr = "HTTP/1.1 505 HTTP Version Not Supported";
        *body_ptr = "505 HTTP Version Not Supported\n";
    }
        
    else if (strcmp(path, "/") == 0) {
        *status_line_ptr = "HTTP/1.1 200 OK";
        *body_ptr = "Hello, world!\n";
    }
        
    else {
        *status_line_ptr = "HTTP/1.1 404 Not Found";
        *body_ptr = "404 Page Not Found\n";
    }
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