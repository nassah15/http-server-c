#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <string.h>  
#include <netinet/in.h>
#include <arpa/inet.h> 
#include <unistd.h>
#define MAX_HEADERS 32

typedef struct {
    char name[128];
    char value[512];
} HttpHeader;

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

        // Extract method, path and version
        char method[16];
        char path[256];
        char version[16];

        if (sscanf(buffer, "%15s %255s %15s", method, path, version) != 3) {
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

        HttpHeader request_headers[MAX_HEADERS];
        int header_count = 0;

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

            if (header_count >= MAX_HEADERS) {
                printf("Too many HTTP headers\n");
                close(client_fd);
                break;
            }

            // put headers inside struct
            // eg request_headers[0].name = Host
            snprintf(request_headers[header_count].name,
            sizeof(request_headers[header_count].name), "%s", name);

            snprintf(request_headers[header_count].value,
            sizeof(request_headers[header_count].value), "%s", value);

            printf("Header: %s\n", request_headers[header_count].name);
            printf("Value: %s\n", request_headers[header_count].value);

            header_count++;
            line = next_line + 2;
        }

        const char *host = get_header(request_headers, header_count, "Host");
        if (host != NULL) {
            printf("Host: %s\n", host);
        }

        // eg  "HTTP/1.1 200 OK" later
        const char *status_line = NULL;
        // eg "Hello, world!\n" later
        const char *body = NULL;
        route_request(method, path, version, &status_line, &body);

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