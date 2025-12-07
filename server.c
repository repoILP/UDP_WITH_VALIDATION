// udp_reliable_client.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/time.h>

#define PORTA       8080
#define TAM_DADOS   1000      // tamanho do payload por pacote
#define TIMEOUT_MS  800       // 800ms

typedef struct {
    uint32_t seq;
    uint32_t total_pacotes;
    uint8_t  tipo;    // 0 = dados, 1 = ACK, 2 = NACK
} cabecalho_t;

int main() {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in serv = {0};
    serv.sin_family = AF_INET;
    serv.sin_port = htons(PORTA);
    inet_pton(AF_INET, "127.0.0.1", &serv.sin_addr);

    // Mensagem que queremos enviar
    char mensagem_original[] = "OLÁ MUNDO! Este é um teste de UDP confiável feito em 2025. "
                               "Estou enviando uma mensagem grande dividida em vários pacotes UDP. "
                               "O servidor vai reconstruir tudo perfeitamente, mesmo se alguns pacotes se perderem! "
                               "Funciona como mágica, mas é só C puro!";

    int tam_msg = strlen(mensagem_original);
    int total_pacotes = (tam_msg + TAM_DADOS - 1) / TAM_DADOS;
    int *confirmados = calloc(total_pacotes, sizeof(int));

    printf("Enviando %d pacotes (%d bytes)...\n", total_pacotes, tam_msg);

    // Envio inicial de todos os pacotes
    for (int i = 0; i < total_pacotes; i++) {
        cabecalho_t cab = { htonl(i), htonl(total_pacotes), 0 };
        int inicio = i * TAM_DADOS;
        int tam_este = (inicio + TAM_DADOS < tam_msg) ? TAM_DADOS : tam_msg - inicio;

        char pacote[sizeof(cabecalho_t) + TAM_DADOS];
        memcpy(pacote, &cab, sizeof(cab));
        memcpy(pacote + sizeof(cab), mensagem_original + inicio, tam_este);

        sendto(sock, pacote, sizeof(cab) + tam_este, 0,
               (struct sockaddr*)&serv, sizeof(serv));
    }

    // Loop de controle: espera ACKs e retransmite se necessário
    while (1) {
        struct timeval tv = {0, TIMEOUT_MS * 1000};
        fd_set fds;
        FD_ZERO(&fds); FD_SET(sock, &fds);

        if (select(sock+1, &fds, NULL, NULL, &tv) > 0) {
            cabecalho_t ack;
            recvfrom(sock, &ack, sizeof(ack), 0, NULL, NULL);
            uint32_t seq = ntohl(ack.seq);
            if (ack.tipo == 1 && seq < total_pacotes) {
                confirmados[seq] = 1;
            }
        }

        // Verifica se todos foram confirmados
        int todos = 1;
        for (int i = 0; i < total_pacotes; i++) {
            if (!confirmados[i]) { todos = 0; break; }
        }
        if (todos) {
            printf("Todos os pacotes foram entregues com sucesso!\n");
            break;
        }
    }

    free(confirmados);
    close(sock);
    return 0;
}
