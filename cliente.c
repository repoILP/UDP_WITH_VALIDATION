// udp_reliable_server.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>

#define PORTA       8080
#define TAM_DADOS   1000
#define MAX_PACOTES 1000

typedef struct {
    uint32_t seq;
    uint32_t total_pacotes;
    uint8_t  tipo;
} cabecalho_t;

int main() {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in eu = {0}, cliente;
    socklen_t tam_cli = sizeof(cliente);

    eu.sin_family = AF_INET;
    eu.sin_addr.s_addr = INADDR_ANY;
    eu.sin_port = htons(PORTA);

    bind(sock, (struct sockaddr*)&eu, sizeof(eu));
    printf("Servidor UDP confiável rodando na porta %d...\n", PORTA);

    char **pacotes = calloc(MAX_PACOTES, sizeof(char*));
    int total_esperado = 0;
    int recebidos = 0;

    while (1) {
        char buffer[sizeof(cabecalho_t) + TAM_DADOS];
        int n = recvfrom(sock, buffer, sizeof(buffer), 0,
                        (struct sockaddr*)&cliente, &tam_cli);

        cabecalho_t *cab = (cabecalho_t*)buffer;
        uint32_t seq = ntohl(cab->seq);
        uint32_t total = ntohl(cab->total_pacotes);

        if (total_esperado == 0) total_esperado = total;  // primeira vez

        if (cab->tipo == 0 && seq < total_esperado) {
            if (!pacotes[seq]) {
                pacotes[seq] = malloc(n - sizeof(cabecalho_t));
                memcpy(pacotes[seq], buffer + sizeof(cabecalho_t), n - sizeof(cabecalho_t));
                recebidos++;
                printf("Pacote %d/%d recebido\n", seq+1, total_esperado);
            }

            // Envia ACK
            cabecalho_t ack = { htonl(seq), 0, 1 };
            sendto(sock, &ack, sizeof(ack), 0, (struct sockaddr*)&cliente, tam_cli);
        }

        // Quando todos chegarem → RECONSTRÓI E MOSTRA!
        if (recebidos == total_esperado && total_esperado > 0) {
            printf("\nTODOS OS PACOTES CHEGARAM!\n");
            printf("════════════════════════════════════════\n");
            printf("DADOS RECONSTRUÍDOS DO CLIENTE:\n\n");

            for (int i = 0; i < total_esperado; i++) {
                printf("%s", pacotes[i]);
                free(pacotes[i]);
            }
            printf("\n");
            printf("════════════════════════════════════════\n");
            printf("Transmissão concluída com sucesso!\n");

            // Limpa para próxima mensagem (opcional)
            recebidos = 0;
            total_esperado = 0;
        }
    }

    close(sock);
    return 0;
}
