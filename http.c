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
#define MAX_SUBMISSIONS 100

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

typedef struct {
    char name[100];
    char email[150];
    char message[500];
} Submission;

static Submission submissions[MAX_SUBMISSIONS];
static int submission_count = 0;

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
static int hex_val(char c);
static void url_decode(char *dst, const char *src, size_t dst_size);
static void extract_form_field(const char *body, const char *key, char *out, size_t out_size);
static void html_escape(char *dst, size_t dst_size, const char *src);
static char *replace_all(const char *src, const char *token, const char *replacement);
static char *render_success_html(const Submission *sub);
static char *build_submissions_cards(void);
static char *render_submissions_html(void);
                    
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

        if (request.body == NULL) {
            close(client_fd);
            continue;
        }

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

        case 507:
            status_message = "Insufficient Storage";
            break;

        case 303:
            status_message =  "See Other";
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
    int header_len = snprintf(headers, sizeof(headers), "%s\r\n", status);
    if (header_len < 0 || (size_t)header_len >= sizeof(headers)) {
        return NULL;
    }

    // any custom headers added via add_response_header()
    for (int i = 0; i < response->header_count; i++) {
        int n = snprintf(
            headers + header_len,
            sizeof(headers) - (size_t)header_len,
            "%s: %s\r\n",
            response->headers[i].name, // eg Location: success\r\n
            response->headers[i].value
        );
        if (n < 0 || (size_t)(header_len + n) >= sizeof(headers)) {
            return NULL;
        }
        header_len += n;
    }

    // if body exists
    if (content_len > 0) {
        int n = snprintf(
            headers + header_len,
            sizeof(headers) - (size_t)header_len,
            "Content-Type: %s\r\n",
            content_type
        );
        if (n < 0 || (size_t)(header_len + n) >= sizeof(headers)) {
            return NULL;
        }
        header_len += n;
    }

    int n = snprintf(
        headers + header_len,
        sizeof(headers) - (size_t)header_len,
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n",
        content_len
    );
    if (n < 0 || (size_t)(header_len + n) >= sizeof(headers)) {
        return NULL;
    }
    header_len += n;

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

// converts single hex char to its int value
static int hex_val(char c) {

    // ASCII '0' is (48) 
    // subtracting 48 gives actual int
    // eg '5' is 53, '5' - '0' is 53 - 48 = 5
    if (c >= '0' && c <= '9') return c - '0';
    // 'a' - 'a' + 10  → 97 - 97 + 10 = 10
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    // 'F' - 'A' + 10 → 70 - 65 + 10 = 15
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 
    application/x-www-form-urlencoded is the default
    content type browsers use to send HTML form data 
    in a POST request body

    name=Grace+Hopper&email=grace%40example.com&message=Hi%21+Need+C+%26+sockets+help.
*/
// Decodes application/x-www-form-urlencoded into dst buffer (NUL-terminated)
// Grace+Hopper turns to Grace hopper in dst
static void url_decode(char *dst, const char *src, size_t dst_size) {
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_size; si++) {
        if (src[si] == '+') {
            dst[di++] = ' ';
            // checks for % and next 2 are non NULL
        } else if (src[si] == '%' && src[si + 1] && src[si + 2]) {
            int hi = hex_val(src[si + 1]); // convert to int eg 2 (0000 0010)
            int lo = hex_val(src[si + 2]);
            if (hi >= 0 && lo >= 0) {
                /* 
                     0010 0000   (hi << 4 = 32)
                    |0000 0110   (lo      =  6)
                    -----------
                    0010 0110   (Result  = 38) and 38 is '&'
                */
                dst[di++] = (char)((hi << 4) | lo); // eg %40 turns to @
                si += 2;
            } 
            else {
                dst[di++] = src[si];
            }
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

// searches raw POST request body for a specific field name(key) like name=Grace
// pulls out its raw value, URL-decodes it, and writes the clean text into out buffer
static void extract_form_field(const char *body, const char *key, char *out, size_t out_size) {
    out[0] = '\0';
    if (!body || !key || out_size == 0) return;

    size_t key_len = strlen(key);
    // eg "name=Grace+Hopper&email=grace%40example.com&message=Hi%21+Need+C+%26+sockets+help.";
    const char *p = body;

    while (*p) {
        // first occurence of '&'
        const char *amp = strchr(p, '&');
        // pointer subtraction gives exact character length of key=value chunk before the '&'
        size_t pair_len = amp ? (size_t)(amp - p) : strlen(p);
        // scans first key_value length to find '='
        const char *eq = memchr(p, '=', pair_len);

        if (eq) {
            // length '=' to start of body
            size_t name_len = (size_t)(eq - p);
            if (name_len == key_len && strncmp(p, key, key_len) == 0) {
                // eg =Grace
                const char *val_start = eq + 1;
                size_t val_len = (size_t)((p + pair_len) - val_start);
                char *raw_val = malloc(val_len + 1);
                if (raw_val) {
                    memcpy(raw_val, val_start, val_len);
                    raw_val[val_len] = '\0';
                    // eg Grace+Hopper to Grace Hopper
                    url_decode(out, raw_val, out_size);
                    free(raw_val);
                }
                return;
            }
        }

        if (!amp) break;
        p = amp + 1;
    }
}

// Turns unsafe HTML characters into safe text (e.g. '<' -> "&lt;")
static void html_escape(char *dst, size_t dst_size, const char *src)
{
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_size; si++) {
        const char *rep = NULL;
        switch (src[si]) {
            case '&':  rep = "&amp;";  break;
            case '<':  rep = "&lt;";   break;
            case '>':  rep = "&gt;";   break;
            case '"':  rep = "&quot;"; break;
            case '\'': rep = "&#39;";  break;
            default:   break;
        }

        if (rep != NULL) {
            size_t rlen = strlen(rep);
            if (di + rlen >= dst_size) break; // stop safely if out of space
            memcpy(dst + di, rep, rlen);
            di += rlen;
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

// Replaces every occurrence of `token` in `src` with `replacement`
// eg {{NAME}} is token replace with Grace
static char *replace_all(const char *src, const char *token, const char *replacement)
{
    size_t token_len = strlen(token);
    size_t rep_len = strlen(replacement);

    // Count how many times token appears so we allocate the exact right size
    size_t count = 0;
    const char *p = src;
    while ((p = strstr(p, token)) != NULL) { // eg {{NAME}}
        count++;
        p += token_len;
    }

    size_t new_len = strlen(src) + count * (rep_len - token_len);
    char *out = malloc(new_len + 1);
    if (!out) return NULL;

    char *w = out;
    p = src;
    const char *match;
    while ((match = strstr(p, token)) != NULL) { // eg {{NAME}}
        size_t chunk = (size_t)(match - p); // bytes before token
        memcpy(w, p, chunk); // copy bytes before token
        w += chunk; 
        memcpy(w, replacement, rep_len); // copy replacement eg Grace
        w += rep_len;
        p = match + token_len; // forward past {{NAME}}
    }
    strcpy(w, p); 
    return out;
}

// Loads public/success.html and fills in the submission safely
static char *render_success_html(const Submission *sub)
{
    size_t file_len = 0;
    char *html = read_file("public/success.html", &file_len);
    if (!html) return NULL;

    char first_raw[100];
    snprintf(first_raw, sizeof(first_raw), "%s", sub->name); // eg Grace Hopper
    char *space = strchr(first_raw, ' ');
    if (space) *space = '\0';

    // Escape buffers (worst case is 6x size because '\'' -> "&#39;")
    char safe_first[600];
    char safe_name[600];
    char safe_email[900];
    char safe_message[3000];

    html_escape(safe_first, sizeof(safe_first), first_raw); // Grace\0 in safe_first
    html_escape(safe_name, sizeof(safe_name), sub->name); // Grace Hopper\0
    html_escape(safe_email, sizeof(safe_email), sub->email); // grace@example.com\0
    html_escape(safe_message, sizeof(safe_message), sub->message); // Hi! Need C &amp; sockets help.\0. & became &amp

    // Swap placeholders one by one
    char *tmp;


    /* 
        <h1>Thanks, {{FIRST_NAME}}!</h1> to
        <h1>Thanks, Grace!</h1>
    */
    tmp = replace_all(html, "{{FIRST_NAME}}", safe_first);
    free(html);
    if (!tmp) return NULL;
    html = tmp;

    /* 
        <p>Full name: {{NAME}} ({{EMAIL}})</p> to 
        <p>Full name: Grace Hopper ({{EMAIL}})</p>
    */
    tmp = replace_all(html, "{{NAME}}", safe_name);
    free(html);
    if (!tmp) return NULL;
    html = tmp;

    /* 
        <p>Full name: {{NAME}} ({{EMAIL}})</p> to 
        <p>Full name: Grace Hopper grace@example.com</p>
    */
    tmp = replace_all(html, "{{EMAIL}}", safe_email);
    free(html);
    if (!tmp) return NULL;
    html = tmp;

    /* 
        <h1>Thanks, {{FIRST_NAME}}!</h1>
        <p>Full name: {{NAME}} ({{EMAIL}})</p>
        <p>Message: {{MESSAGE}}</p>

        <h1>Thanks, Grace!</h1>
        <p>Full name: Grace Hopper grace@example.com</p>
        <p>Message: Hi! Need C &amp; sockets help</p>
    */
    tmp = replace_all(html, "{{MESSAGE}}", safe_message);
    free(html);
    if (!tmp) return NULL;
    html = tmp;

    return html;
}

// builds html card
static char *build_submissions_cards(void)
{
    if (submission_count == 0) {
        return strdup("<div class=\"empty\">No submissions yet.</div>");
    }

    // max size out can hold
    size_t cap = 2048;
    // how many inside out
    size_t len = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    out[0] = '\0';

    // Newest first
    for (int i = submission_count - 1; i >= 0; i--) {
        const Submission *s = &submissions[i];

        char safe_name[600];
        char safe_email[900];
        char safe_message[3000];
        html_escape(safe_name, sizeof(safe_name), s->name); // eg Grace Hopper\0
        html_escape(safe_email, sizeof(safe_email), s->email); // eg grace@example.com\0
        html_escape(safe_message, sizeof(safe_message), s->message); // eg Hi! Need C &amp; sockets help.\0. & became &amp

        char card[4800];
        int n = snprintf(
            card,
            sizeof(card),
            "<article class=\"submission-card\">"
            "<h3 class=\"sub-name\">%s</h3>"
            "<p class=\"sub-email\">%s</p>"
            "<p class=\"sub-message\">%s</p>"
            "<p class=\"sub-id\">Submission #%d</p>"
            "</article>",
            safe_name,
            safe_email,
            safe_message,
            i + 1
        );
        if (n < 0) {
            free(out);
            return NULL;
        }

        if (len + (size_t)n + 1 > cap) {
            while (len + (size_t)n + 1 > cap) cap *= 2;
            char *next = realloc(out, cap);
            if (!next) {
                free(out);
                return NULL;
            }
            out = next; // realloc if needed eg 2048 x 2 
        }

        memcpy(out + len, card, (size_t)n + 1);
        len += (size_t)n;
    }

    return out;
}

static char *render_submissions_html(void)
{
    size_t file_len = 0;
    char *html = read_file("public/submissions.html", &file_len);
    if (!html) return NULL;

    char *cards = build_submissions_cards(); 
    if (!cards) {
        free(html);
        return NULL;
    }

    char count_str[32];
    snprintf(count_str, sizeof(count_str), "%d", submission_count);

    char *tmp = replace_all(html, "{{COUNT}}", count_str); // eg {{COUNT}} with 3
    free(html);
    if (!tmp) {
        free(cards);
        return NULL;
    }
    html = tmp;

    // eg {{SUBMISSIONS_CARDS}} with actual card built from build_submissions_cards()
    tmp = replace_all(html, "{{SUBMISSIONS_CARDS}}", cards);
    free(cards);
    free(html);
    return tmp;
}

void handle_get(HttpRequest *request, HttpResponse *response)
{
    if (strcmp(request->path, "/") == 0) {
        set_file_response(response, 200, "public/index.html");
    } 

    else if (strcmp(request->path, "/about") == 0) {
        set_file_response(response, 200, "public/about.html");
    } 

    else if (strcmp(request->path, "/success") == 0) {
        if (submission_count == 0) {
            set_file_response(response, 404, "public/no-submissions.html");
            return;
        }

        // eg replace  {{NAME}} with Grace in html file
        char *page = render_success_html(&submissions[submission_count - 1]); 
        if (!page) {
            set_response_body(response, 500, "Failed to load success page\n");
            return;
        }

        set_status(response, 200);
        response->content_type = "text/html";
        response->body = page;
        response->body_length = strlen(page);
    } 

    else if (strcmp(request->path, "/submissions") == 0) {
        char *page = render_submissions_html(); // replace {{COUNT}} and {{SUBMISSIONS_CARDS}} with number and card
        if (!page) {
            set_response_body(response, 500, "Failed to load submissions page\n");
            return;
        }

        set_status(response, 200);
        response->content_type = "text/html";
        response->body = page;
        response->body_length = strlen(page);
    }

    else {
        set_file_response(response, 404, "public/404.html");
    }
}

void handle_post(HttpRequest *request, HttpResponse *response)
{
    if (strcmp(request->path, "/echo") == 0) {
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
        return;
    }

    if (strcmp(request->path, "/submit") != 0) {
        set_response_body(response, 404, "Not Found\n");
        return;
    }
    
    if (request->content_length < 0 || request->content_length > 65536) {
        set_response_body(response, 400, "Invalid Content-Length\n");
        return;
    }

    const char *ctype = get_header(request->headers, request->header_count, "Content-Type");
    if (ctype && strncasecmp(ctype, "application/x-www-form-urlencoded", 33) != 0) {
        set_response_body(response, 400, "Unsupported Content-Type\n");
        return;
    }

    if (submission_count >= MAX_SUBMISSIONS) {
        set_response_body(response, 507, "Submission storage is full\n");
        return;
    }

    Submission sub = {0};
    const char *body = request->body ? request->body : "";

    // eg Grace+Hopper into Grace Hopper to sub.name
    extract_form_field(body, "name", sub.name, sizeof(sub.name));
    // eg grace@example.com
    extract_form_field(body, "email", sub.email, sizeof(sub.email));
    // eg Hello
    extract_form_field(body, "message", sub.message, sizeof(sub.message));

    if (sub.name[0] == '\0' || sub.email[0] == '\0' || sub.message[0] == '\0') {
        set_response_body(response, 400, "Missing required fields\n");
        return;
    }

    submissions[submission_count++] = sub;
    set_status(response, 303); // eg HTTP/1.1 303 See Other
    
    // eg print into HttpResponse.headers.name[0] = location
    // HttpResponse.headers.value[0] = /success
    add_response_header(response, "Location", "/success");
    response->body = NULL;
    response->body_length = 0;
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
