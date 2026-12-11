# MDI 360 · Emissor de senhas ESP32-S3

Sketch Arduino independente, preparado para ESP32-S3-N16R8. Não modifica o servidor nem o aplicativo Android. Mantém simultaneamente Wi-Fi cliente (STA) e ponto de acesso (AP); configuração local em `http://192.168.4.1`. SSID do AP: `MDI360-ESP`; senha inicial: `mdi360setup`. Rede Wi-Fi e GPIO são guardados na NVS; o token de emissor nunca aparece na página.

## Abrir e gravar pela Arduino IDE

1. Abra `Arduino/TotemESP32/TotemESP32.ino`.
2. No Gerenciador de Bibliotecas, instale **ArduinoJson 7**.
3. Em Ferramentas, selecione **ESP32S3 Dev Module**, Flash Size **16MB**, PSRAM **OPI PSRAM**, Partition Scheme **Huge APP**, USB CDC On Boot **Enabled**.
4. Selecione a porta COM do ESP (neste computador foi detectada como COM4) e clique em **Upload**. Se a porta estiver ocupada, feche o Monitor Serial/Plotter e tente de novo.
5. Após gravar, conecte o computador ao AP `MDI360-ESP` (senha inicial `mdi360setup`) e acesse `http://192.168.4.1`.
6. Informe a rede Wi-Fi do estabelecimento e salve. O código de pareamento aparecerá na página depois que o ESP conectar ao servidor.
7. No Studio, vincule o código ao emissor/fila. Os botões só emitem depois de o status aparecer como vinculado.

GPIO padrão: 4 (normal), 5 (preferencial), 6 (chamar). Botões devem ligar o GPIO ao GND; as entradas usam `INPUT_PULLUP` e debounce por borda. Confirme o pinout do seu módulo/placa antes de conectar fios. A validação da página bloqueia GPIOs comuns de USB, boot e memória, mas não substitui a conferência elétrica do hardware.

## Limitação de chamadas no servidor atual

O endpoint `/api/public/queue/call` atualmente autentica um token de terminal Android com modo `caller`, e não aceita o token gerado para emissores web. O firmware mantém o GPIO e reporta explicitamente que a ação não é suportada; não simula sucesso nem faz chamadas duplicadas. Para habilitar chamada de senha neste ESP será necessária uma alteração aditiva no MDI360 que autorize o token de emissor e vincule o operador/guichê. Nenhum código do servidor foi alterado nesta entrega.

## Segurança e operação

- O endpoint de registro devolve um bearer token permanente, guardado na NVS. Trate acesso físico/serial como acesso privilegiado e não compartilhe logs com tokens.
- O AP usa a senha provisória conhecida `mdi360setup`; troque-a no código antes de instalação em cliente e não exponha o AP em ambiente público.
- HTTPS valida o certificado usando a raiz GTS Root R4, que é a autoridade observada no certificado atual de `mdi.360bh.com.br`. Se a cadeia TLS do domínio mudar, atualize a CA no sketch e teste antes de usar.
- Não há impressão neste protótipo; a emissão usa `printEligible=false`.
- Esta versão usa o AP para configuração; BLE não é necessário para o fluxo inicial.
- Nunca reutilize um ESP clonado com token copiado; cada unidade registra sua própria identidade.

## Contrato conferido no MDI360

- `POST /api/public/emitter/register` → `{ emitterToken, pairingCode, expiresAt }` (retry Bearer preserva identidade/código vigente).
- `GET /api/public/emitter/status` com `Authorization: Bearer ...` → `waiting`, `linked`, `suspended`, `EMITTER_UNKNOWN` ou `EMITTER_EXPIRED`.
- `POST /api/public/queue/issue` → body `{ kind: "normal"|"priority", printEligible: false }`; aceita o token do emissor vinculado.
- `POST /api/public/queue/call` foi inspecionado e não aceita token de emissor; ver limitação acima.
