#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <string.h>  
#include <netinet/in.h>
#include <arpa/inet.h> 
#include <unistd.h>




int main()
{   
    
    int my_socket = socket(AF_INET, SOCK_STREAM, 0); // ipv4 address, tcp

    if (my_socket < 0) {
        perror("Socket creation failed");
        return 1;
    }

    // Declare ipv4 structure
    struct sockaddr_in my_addr;

    // Clear the memory
    memset(&my_addr, 0, sizeof(my_addr));

    my_addr.sin_family = AF_INET; // Ipv4 address family
    my_addr.sin_port = htons(8080); // Port (converted to network byte order)
    my_addr.sin_addr.s_addr = INADDR_ANY; // Listen on all available network interfaces

    // Allow binding to a port that is currently in the TIME_WAIT state
    int opt = 1;
    if (setsockopt(my_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("setsockopt failed");
        return 1;
    }

    if (bind(my_socket, (struct sockaddr *)&my_addr, sizeof(my_addr)) < 0) {
    perror("Bind failed");
    return 1;
    }

    if (listen(my_socket, SOMAXCONN) < 0) {
        perror("Listen failed");
        return 1;
    }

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
        }

        char buffer[4096];
        ssize_t bytes_read = read(client_fd, buffer, sizeof(buffer) - 1);
        buffer[bytes_read] = '\0';
        printf("Received %zd bytes:\n%s\n", bytes_read, buffer);

        char method[16];
        char path[256];
        char version[16];

        // width limit ensures sscanf never writes more than intended
        sscanf(buffer, "%15s %255s %15s", method, path, version);

        const char *status_line;
        const char *body;

        if (strcmp(method, "GET") != 0) {
            status_line = "HTTP/1.1 405 Method Not Allowed";
            body = "405 Method Not Allowed\n";
        }
        
        else if (strcmp(version, "HTTP/1.1") != 0) {
            status_line = "HTTP/1.1 505 HTTP Version Not Supported";
            body = "505 HTTP Version Not Supported\n";
        }
        
        else if (strcmp(path, "/") == 0) {
            status_line = "HTTP/1.1 200 OK";
            body = "Hello, world!\n";
        }
        
        else {
            status_line = "HTTP/1.1 404 Not Found";
            body = "404 Page Not Found\n";
        }

        size_t body_len = strlen(body);
        char response[512];
        snprintf(response, sizeof(response),
        "%s\r\n"
        "Content-Type: text/plain\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        status_line, body_len, body);

        write(client_fd, response, strlen(response));
        close(client_fd);

    }
        close(my_socket);

        return 0;

}