# UDP_WITH_VALIDATION
# UDP Confiável em C puro (2025)

Um protocolo de transporte confiável e ordenado construído **sobre UDP bruto**, implementado do zero em C — sem bibliotecas externas além da libc.

Funciona exatamente como você imaginou:
- Divide mensagens grandes em pacotes numerados
- Envia tudo via UDP (rápido, sem conexão)
- O receptor reconstrói na ordem correta
- Detecta pacotes perdidos automaticamente
- Pede retransmissão seletiva (NACK)
- Só termina quando **100% dos dados chegam perfeitamente**

Ideal para:
- Jogos online (tipo Quake/Valorant)
- Streaming com baixa latência
- Chat em tempo real
- Qualquer aplicação que quer velocidade do UDP + garantia do TCP

### Demonstração (funciona agora!)

```bash
# Terminal 1 — Servidor
./server

# Terminal 2 — Cliente
./client
