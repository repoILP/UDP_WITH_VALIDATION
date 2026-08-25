# RUDP Reliable

> **Reliable and ordered transport over raw UDP, implemented in C.**

Este projeto implementa um protocolo experimental de transporte confiável sobre UDP, sem depender de TCP ou bibliotecas externas.

A implementação parte da ideia simples do primeiro protótipo — dividir uma mensagem em pacotes numerados e reconstruí-la no receptor — e adiciona os mecanismos necessários para transformar essa ideia em um protocolo realmente orientado à confiabilidade.

## O que o protocolo implementa

- UDP bruto (`SOCK_DGRAM`)
- fragmentação de mensagens
- número de sequência
- número total de pacotes
- `transfer_id` para separar transmissões
- armazenamento fora de ordem
- reconstrução ordenada
- ACK individual
- NACK seletivo
- retransmissão
- timeout
- limite de tentativas
- CRC32
- detecção de pacotes corrompidos
- detecção de pacotes duplicados
- validação de tamanho
- limite máximo de pacotes
- mensagem explícita de `FIN`
- proteção contra pacotes malformados

---

# Arquitetura

```text
                    UDP
                     │
                     ▼
             ┌───────────────┐
             │ RUDP Header   │
             │               │
             │ transfer_id  │
             │ seq          │
             │ total        │
             │ payload_len  │
             │ CRC32        │
             └───────┬───────┘
                     │
          ┌──────────┴──────────┐
          ▼                     ▼
       CLIENTE               SERVIDOR
          │                     │
          │ DATA ─────────────► │
          │                     │
          │ ◄──────────── ACK   │
          │                     │
          │ ◄─────────── NACK   │
          │                     │
          │ DATA (retrans.) ──► │
          │                     │
          │ FIN ──────────────► │
          │                     │
          ▼                     ▼
       mensagem             reconstrução
```

---

# Estrutura do pacote

Cada datagrama possui um cabeçalho:

```c
typedef struct {
    uint32_t magic;
    uint8_t  version;
    uint8_t  type;
    uint16_t payload_len;

    uint32_t transfer_id;
    uint32_t seq;
    uint32_t total_packets;

    uint32_t crc32;
} rudp_header_t;
```

O pacote é:

```text
+-------------------------------+
|          RUDP HEADER           |
+-------------------------------+
|             DATA               |
|        até 1000 bytes          |
+-------------------------------+
```

---

# Campos

| Campo | Função |
|---|---|
| `magic` | identifica um pacote RUDP |
| `version` | versão do protocolo |
| `type` | DATA, ACK, NACK, FIN ou ERROR |
| `payload_len` | tamanho do conteúdo |
| `transfer_id` | identifica a transmissão |
| `seq` | posição do pacote |
| `total_packets` | quantidade total |
| `crc32` | valida integridade do payload |

---

# Fluxo de uma transmissão

Suponha que uma mensagem tenha 2500 bytes.

Com:

```text
RUDP_MAX_DATA = 1000
```

ela será dividida em:

```text
packet 0 → 1000 bytes
packet 1 → 1000 bytes
packet 2 → 500 bytes
```

O cliente envia:

```text
DATA seq=0
DATA seq=1
DATA seq=2
```

O servidor pode receber:

```text
seq=1
seq=0
seq=2
```

Isso não é um problema.

Os pacotes ficam armazenados por índice:

```text
packets[0]
packets[1]
packets[2]
```

e são reconstruídos nessa ordem.

---

# ACK

Depois de validar um pacote, o servidor responde:

```text
ACK(seq)
```

Por exemplo:

```text
DATA 0 ─────────►
      ◄───────── ACK 0

DATA 1 ─────────►
      ◄───────── ACK 1
```

Se o ACK for perdido:

```text
DATA 0 ─────────►
      ◄───────── ACK 0   X perdido
```

o cliente não marca o pacote como confirmado.

Após o timeout, ele retransmite:

```text
DATA 0 ─────────►
      ◄───────── ACK 0
```

---

# NACK

Se o servidor receber um pacote cujo CRC não corresponde ao payload:

```text
CRC recebido != CRC calculado
```

ele envia:

```text
NACK(seq)
```

O cliente então retransmite apenas aquele pacote.

```text
DATA 7 ─────────►
                 X CRC inválido

      ◄───────── NACK 7

DATA 7 ─────────►
      ◄───────── ACK 7
```

Isso é **retransmissão seletiva**, em vez de reenviar a mensagem inteira.

---

# Timeout

UDP não garante entrega.

Portanto, o cliente mantém os pacotes ainda não confirmados.

Se o timeout expirar:

```text
ACK recebido?
     │
 ┌───┴───┐
SIM     NÃO
 │        │
 ▼        ▼
próximo  retransmitir
```

Somente os pacotes que ainda não receberam ACK são retransmitidos.

Existe também um limite:

```c
#define RUDP_MAX_RETRIES 10
```

Isso evita que o cliente retransmita infinitamente em caso de falha permanente.

---

# CRC32

O servidor não confia apenas no fato de o pacote ter chegado.

Ele calcula:

```text
CRC32(payload)
```

e compara com o CRC enviado no cabeçalho.

Formalmente:

\[
CRC_{recebido} = CRC_{calculado}
\]

Se:

\[
CRC_{recebido} \neq CRC_{calculado}
\]

o pacote é considerado inválido.

Nesse caso:

```text
NACK(seq)
```

é enviado.

> CRC detecta corrupção acidental. Ele não é um mecanismo criptográfico e não fornece autenticação.

---

# Deduplicação

UDP pode entregar um pacote duplicado.

Por exemplo:

```text
DATA 4
DATA 4
DATA 4
```

O servidor mantém:

```c
packets[seq].received
```

Se o pacote já foi recebido, o payload não é armazenado novamente.

Entretanto, o servidor **envia ACK novamente**.

Isso é importante.

Se o primeiro ACK foi perdido:

```text
DATA 4 ─────►
      ◄──── ACK 4  X perdido

DATA 4 ─────►
      ◄──── ACK 4
```

o cliente finalmente consegue confirmar o pacote.

---

# `transfer_id`

Somente `seq` não é suficiente para identificar uma transmissão.

Imagine:

```text
transfer A:
seq 0
seq 1
seq 2
```

terminando e imediatamente começando:

```text
transfer B:
seq 0
seq 1
seq 2
```

Um pacote atrasado da transmissão A poderia ser confundido com um pacote da transmissão B.

Por isso cada transmissão recebe:

```text
transfer_id
```

O protocolo trabalha conceitualmente com:

\[
(transfer\_id, seq)
\]

como identidade do pacote.

---

# Validação

O servidor valida:

- tamanho mínimo do datagrama;
- `magic`;
- versão;
- tamanho do payload;
- consistência entre payload e tamanho recebido;
- quantidade total de pacotes;
- sequência;
- `transfer_id`;
- CRC32.

Isso impede que um pacote simplesmente seja interpretado como válido porque possui bytes suficientes para parecer um cabeçalho.

---

# Limites

A implementação utiliza:

```c
#define RUDP_MAX_DATA 1000
#define RUDP_MAX_PACKETS 1000
```

Portanto, uma transmissão possui no máximo:

\[
1000 \times 1000
\]

bytes:

```text
1.000.000 bytes
```

ou aproximadamente:

```text
1 MB
```

Esses limites são deliberados para manter o protocolo experimental simples e evitar alocações arbitrariamente grandes.

---

# Compilação

Linux:

```bash
make
```

ou manualmente:

```bash
gcc -Wall -Wextra -Wpedantic -O2 -std=c11 server.c protocol.c -o server
gcc -Wall -Wextra -Wpedantic -O2 -std=c11 client.c protocol.c -o client
```

---

# Execução

Primeiro o servidor:

```bash
./server
```

Depois o cliente:

```bash
./client "Olá, servidor!"
```

Para enviar uma mensagem maior:

```bash
./client "Esta é uma mensagem sendo fragmentada em pacotes UDP e reconstruída pelo servidor."
```

---

# Exemplo

Servidor:

```text
RUDP server listening on UDP port 8080

New transfer: id=123456, packets=3
Received packet 1/3
Received packet 3/3
Received packet 2/3

========================================
TRANSFER COMPLETE
Reconstructed message:

Olá, servidor! Esta mensagem chegou através do protocolo RUDP.

========================================
```

Cliente:

```text
Sending 63 bytes in 1 packets...
Sent packet 1/1 (attempt 1)
ACK 1/1
Transfer completed successfully.
```

---

# Propriedade de completude

Considere os pacotes:

\[
P=\{p_0,p_1,\ldots,p_{n-1}\}
\]

A transmissão é considerada completa quando:

\[
\forall i\in\{0,\ldots,n-1\},
\quad
received(i)=true
\]

ou equivalentemente:

\[
received\_packets=n
\]

Somente então o servidor executa:

```text
p₀ || p₁ || p₂ || ... || pₙ₋₁
```

onde `||` representa concatenação.

---

# O que este protocolo garante

Dentro do modelo implementado, o protocolo fornece:

### Ordenação

Os dados são reconstruídos segundo:

\[
seq=0,1,2,\ldots,n-1
\]

### Detecção de perda

A ausência de ACK após um timeout torna o pacote elegível para retransmissão.

### Retransmissão

Pacotes não confirmados podem ser enviados novamente.

### Detecção de corrupção

CRC32 permite detectar alterações acidentais no payload.

### Deduplicação

O mesmo `seq` não é armazenado duas vezes.

### Integridade da mensagem

O servidor só reconstrói a mensagem quando todos os pacotes foram recebidos e validados.

---

# O que ele ainda NÃO implementa

Este projeto é um **RUDP experimental**, não uma implementação completa de TCP.

Ainda não existem:

- congestion control;
- sliding window real;
- controle adaptativo de RTT;
- selective acknowledgment em bitmap;
- autenticação;
- criptografia;
- controle de fluxo;
- PMTU discovery;
- múltiplas transferências simultâneas;
- persistência de estado;
- prevenção sofisticada contra replay;
- mecanismos avançados contra ataques DoS.

Portanto, ele **não deve ser utilizado como substituto de TCP/QUIC em produção** sem uma camada de engenharia adicional.

---

# Próximas evoluções

A arquitetura permite evoluir para:

```text
RUDP v1
 │
 ├── ACK
 ├── NACK
 ├── timeout
 └── CRC32
      │
      ▼
RUDP v2
 │
 ├── sliding window
 ├── cumulative ACK
 ├── SACK/bitmap
 ├── RTT estimation
 └── adaptive retransmission
      │
      ▼
RUDP v3
 │
 ├── congestion control
 ├── encryption
 ├── authentication
 └── multiplexing
```

A evolução mais importante provavelmente será substituir o envio de todos os pacotes não confirmados por uma **janela deslizante**.

Em vez de:

```text
0 1 2 3 4 5 6 7 ...
```

esperar ACKs individualmente, o cliente poderá manter:

```text
[0 1 2 3 4 5 6 7]
          ↑
        janela
```

permitindo vários pacotes simultaneamente em trânsito.

Isso aproxima o protocolo dos mecanismos utilizados por transportes confiáveis reais.

---

# Licença

Projeto experimental para estudo de:

- redes;
- UDP;
- protocolos de transporte;
- confiabilidade;
- retransmissão;
- controle de erros;
- estruturas de dados;
- programação de sistemas em C.
