#include <asm-generic/socket.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include "file.h"
#include "methods.h"

#define PORT "8080"
#define BACKLOG 10

void handleHeadParsing(char *requestData);

void routing(route *routes, int routesLength, int requestfd, char *method,
             char *path);

int sttp(char *root, route *routes, int routesLength) {
  struct addrinfo hints, *res;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;

  int getAddrInfo = getaddrinfo(NULL, PORT, &hints, &res);
  if (getAddrInfo != 0) {
    fprintf(stderr, "getaddrinfo failed:%s\n", gai_strerror(getAddrInfo));
    return 1;
  }

  int sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);

  int yes = 1;
  setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

  int bindStatus = bind(sockfd, res->ai_addr, res->ai_addrlen);

  if (bindStatus != 0) {
    perror("bind");
    exit(1);
  }

  struct sockaddr_in requestAddr;
  socklen_t requestSize;
  int listenCode = listen(sockfd, BACKLOG);
  if (listenCode != 0) {
    exit(-1);
  }
  printf("Waiting for request\n");
  while (1) {
    requestSize = sizeof requestAddr;
    int requestfd =
        accept(sockfd, (struct sockaddr *)&requestAddr, &requestSize);

    if (requestfd == -1) {
      perror("accept");
      continue;
    }
    int pid = fork();
    if (pid == -1) {
      perror("fork");
      close(requestfd);
      continue;
    }
    if (pid != 0) {
      close(requestfd);
      continue;
    }
    close(sockfd);

    char requestData[8192];
    int bytesRecieved = recv(requestfd, requestData, sizeof requestData - 1, 0);
    if (bytesRecieved > 0) {
      requestData[bytesRecieved] = '\0';
    } else {
      close(requestfd);
      exit(0);
    }
    char method[8], path[8192], version[8];
    if (sscanf(requestData, "%7s %8191s %7s", method, path, version) != 3 ||
        root == NULL) {
      sendWithCode(requestfd, 400, 0);
      close(requestfd);
      exit(0);
    }

    if (strstr(path, "..") != NULL) {
      sendWithCode(requestfd, 400, 0);
      close(requestfd);
      printf("DANGER DANGER\n");
      exit(0);
    }

    routing(routes, routesLength, requestfd, method, path);
    handleHeadParsing(requestData);

    char responseData[4096];
    char pathToFile[strlen(root) + strlen(path) + 2];
    snprintf(pathToFile, sizeof pathToFile, "%s/%s", root, path);
    char *questionMarkInd = strchr(pathToFile, '?');
    if (questionMarkInd != NULL) {
      questionMarkInd[0] = '\0';
    }
    FILE *fp = fopen(pathToFile, "rb");

    if (fp == NULL) {
      sendWithCode(requestfd, 404, 0);
      close(requestfd);
      exit(0);
    }
    char *body = getFileContents(fp);
    if (body == NULL) {
      sendWithCode(requestfd, 404, 0);
      fclose(fp);
      close(requestfd);
      exit(0);
    }
    fclose(fp);

    // TODO: Consider adding Date header
    if (strcmp(method, "HEAD") == 0) {
      snprintf(responseData, sizeof responseData,
               "HTTP/1.1 200 OK\r\n"
               "Content-Length: %zu\r\n"
               "Content-type: %s\r\n"
               "\r\n",
               strlen(body), getContentType(pathToFile));
    } else if (strcmp(method, "GET") == 0) {
      snprintf(responseData, sizeof responseData,
               "HTTP/1.1 200 OK\r\n"
               "Content-Length: %zu\r\n"
               "Content-type: %s\r\n"
               "\r\n"
               "%s",
               strlen(body), getContentType(pathToFile), body);
    } else {
      snprintf(responseData, sizeof responseData,
               "HTTP/1.1 405 Method Not Allowed\r\n"
               "Allow: GET, HEAD\r\n"
               "\r\n");
    }

    int responseLength = strlen(responseData);
    int sendCode = send(requestfd, responseData, responseLength, 0);
    if (sendCode == -1) {
      perror("send");
    }
    free(body);
    exit(0);
  }
}

void handleHeadParsing(char *requestData) {
  char *copiedRequestData = strdup(requestData);
  char *state;
  char *line = strtok_r(copiedRequestData, "\r\n", &state);
  line = strtok_r(NULL, "\r\n", &state);
  while (line != NULL) {
    line = strtok_r(NULL, "\r\n", &state);
  }
  free(copiedRequestData);
}

void routing(route *routes, int routesLength, int requestfd, char *method,
             char *path) {
  int ranAction = 0;
  for (int i = 0; i < routesLength; i++) {
    route route = routes[i];
    if (route.action == NULL || route.args == NULL || route.method == NULL ||
        route.path == NULL) {
      continue;
    }
    char response[4096];
    memset(response, 0, sizeof response);
    if (strcmp(method, route.method) != 0 || strcmp(path, route.path) != 0) {
      continue;
    }

    int stat = route.action(response, sizeof(response), route.method,
                            route.path, route.args);
    ranAction = 1;
    if (stat != 0) {
      sendWithCode(requestfd, 400, 0);
      break;
    }
    stat = send(requestfd, response, strlen(response), 0);
    if (stat == -1) {
      perror("send");
      sendWithCode(requestfd, 400, 0);
    }
    break;
  }

  if (ranAction) {
    close(requestfd);
    exit(0);
  }
}
