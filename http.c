#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <string.h>  
#include <netinet/in.h>
#include <arpa/inet.h> 




int main()
{   
    
    int my_socket = socket(AF_INET, SOCK_STREAM, 0); // ipv4 address, tcp

    if (my_socket < 0) {
        perror("Socket creation failed");
        return 1;
    }
    else {
        printf("%d\n", my_socket);
    }

    // Declare ipv4 structure
    struct sockaddr_in my_addr;

    // Clear the memory
    memset(&my_addr, 0, sizeof(my_addr));

    my_addr.sin_family = AF_INET; // Ipv4 address family
    my_addr.sin_port = htons(8080); // Port (converted to network byte order)
    my_addr.sin_addr.s_addr = INADDR_ANY; // Listen on all available network interfaces

    if (bind(my_socket, (struct sockaddr *)&my_addr, sizeof(my_addr)) < 0) {
    perror("Bind failed");
    return 1;
    }

    if (listen(my_socket, SOMAXCONN) < 0) {
        perror("Listen failed");
        return 1;
    }

    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    int client_fd = accept(my_socket, (struct sockaddr *)&client_addr, &addr_len);

    if (client_fd < 0) {
        perror("accept failed");
        return 1;
    }

    else {
        printf("%d\n", client_fd);
        printf("Client IP: %s\n", inet_ntoa(client_addr.sin_addr));
    }

    return 0;
}
