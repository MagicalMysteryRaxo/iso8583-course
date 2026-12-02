
#include <iostream>
#include <string>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "logger.hpp"
#include <netinet/in.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <thread>

bool parseAddress(const std::string& address,
                  std::string& ip, int& port) {

    size_t colon = address.find(':');

    if (colon == std::string::npos) {
        return false;
    }

    ip = address.substr(0, colon);
    std::string portStr = address.substr(colon + 1);

    // Validate the IP address
    in_addr testAddress{};

    if (inet_pton(AF_INET, ip.c_str(), &testAddress) != 1) {
        return false;
    }

    // Validate the port
    if (portStr.empty() ||
        portStr.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }

    try {
        port = std::stoi(portStr);
    } catch (...) {
        return false;
    }

    if (port < 1 || port > 65535) {
        return false;
    }

    return true;
}


bool sendAll(int socketFD, const char* buffer, size_t length) {

    size_t totalSent = 0;

    while (totalSent < length) {

        ssize_t bytesSent = send(
            socketFD,
            buffer + totalSent,
            length - totalSent,
            MSG_NOSIGNAL
        );

        if (bytesSent == -1 && errno == EINTR) {
            continue;
        }

        if (bytesSent <= 0) {
            return false;
        }

        totalSent += bytesSent;
    }

    return true;
}


void forwardBytes(int sourceSocket, int destinationSocket) {

    char buffer[4096];

    while (true) {

        ssize_t bytesReceived = recv(
            sourceSocket,
            buffer,
            sizeof(buffer),
            0
        );

        if (bytesReceived == 0) {
            Logger::log("INFO", "Peer finished sending");
            shutdown(destinationSocket, SHUT_WR);
            return;
        }

        if (bytesReceived == -1) {

            if (errno == EINTR) {
                continue;
            }

            Logger::log("ERROR", std::string("Receive failed: ")
                        + std::strerror(errno));

            shutdown(sourceSocket, SHUT_RDWR);
            shutdown(destinationSocket, SHUT_RDWR);
            return;
        }

        if (!sendAll(destinationSocket, buffer, bytesReceived)) {

            Logger::log("ERROR", "Failed to forward bytes");

            shutdown(sourceSocket, SHUT_RDWR);
            shutdown(destinationSocket, SHUT_RDWR);
            return;
        }

        Logger::log("INFO", "Forwarded "
                    + std::to_string(bytesReceived)
                    + " bytes");
    }
}

void handleClient(int clientSocket,
                  std::string authorizerIP,
                  int authorizerPort) {

    Logger::log("INFO", "Worker started");

    int authorizerSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (authorizerSocket == -1) {
        Logger::log("ERROR", "Failed to create authorizer socket");
        close(clientSocket);
        return;
    }

    sockaddr_in authorizerAddress{};

    authorizerAddress.sin_family = AF_INET;
    authorizerAddress.sin_port = htons(authorizerPort);

    inet_pton(AF_INET, authorizerIP.c_str(),
              &authorizerAddress.sin_addr);

    if (connect(authorizerSocket,
                reinterpret_cast<sockaddr*>(&authorizerAddress),
                sizeof(authorizerAddress)) == -1) {

        Logger::log("ERROR", std::string("Authorizer connection failed: ")
                    + std::strerror(errno));

        close(authorizerSocket);
        close(clientSocket);
        return;
    }

    
    Logger::log("INFO", "Connected to authorizer");

    std::thread clientToAuthorizer(
        forwardBytes,
        clientSocket,
        authorizerSocket
    );

    forwardBytes(authorizerSocket, clientSocket);

    clientToAuthorizer.join();

    close(authorizerSocket);
    close(clientSocket);

    Logger::log("INFO", "Worker finished");

}


int main(int argc, char* argv[]) {

    if (argc != 3) {
        Logger::log("ERROR", "Usage: ./gateway IP:port IP:port");
        return 1;
    }

    std::string listenIP, authorizerIP;
    int listenPort, authorizerPort;

    if (!parseAddress(argv[1], listenIP, listenPort)) {
        Logger::log("ERROR", "Invalid listening address");
        return 1;
    }

    if (!parseAddress(argv[2], authorizerIP, authorizerPort)) {
        Logger::log("ERROR", "Invalid authorizer address");
        return 1;
    }

    Logger::log("INFO", "Program started");
    Logger::log("INFO", "Listening address: " + listenIP
                + ":" + std::to_string(listenPort));
    Logger::log("INFO", "Authorizer address: " + authorizerIP
                + ":" + std::to_string(authorizerPort));

    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (serverSocket == -1) {
        Logger::log("ERROR", "Failed to create socket");
        return 1;
    }

    Logger::log("INFO", "Socket created successfully");

    sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(listenPort);

    inet_pton(AF_INET, listenIP.c_str(),
            &serverAddress.sin_addr);

    if (bind(serverSocket,
            reinterpret_cast<sockaddr*>(&serverAddress),
            sizeof(serverAddress)) == -1) {

        Logger::log("ERROR", std::string("Failed to bind socket: ")
            + std::strerror(errno));
        close(serverSocket);
        return 1;
    }

    Logger::log("INFO", "Socket bound successfully");

    if (listen(serverSocket, SOMAXCONN) == -1) {
        Logger::log("ERROR", std::string("Failed to listen: ")
                    + std::strerror(errno));
        close(serverSocket);
        return 1;
    }

    Logger::log("INFO", "Gateway is listening for connections");

    
    while (true) {

        int clientSocket = accept(serverSocket, nullptr, nullptr);

        if (clientSocket == -1) {
            Logger::log("ERROR", std::string("Failed to accept client: ")
                        + std::strerror(errno));
            continue;
        }

        Logger::log("INFO", "Client connected");

        std::thread worker(handleClient, clientSocket,
                   authorizerIP, authorizerPort);

        worker.detach();
    }

    return 0;
}
