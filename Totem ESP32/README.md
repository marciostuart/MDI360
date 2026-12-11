# MDI 360 · Emissor de senhas ESP32-S3

Firmware Arduino independente para ESP32-S3-N16R8. Este diretório não altera o servidor MDI 360 nem o aplicativo Android. O ESP mantém Wi-Fi cliente e ponto de acesso simultâneos; configuração local em `http://192.168.4.1` (AP `MDI360-ESP`, senha inicial `mdi360setup`).

## Preparar e gravar

1. Abra `Arduino/TotemESP32/TotemESP32.ino` na Arduino IDE.
2. Instale **ArduinoJson 7** pelo Gerenciador de Bibliotecas.
3. Selecione a placa **ESP32S3 Dev Module**, Flash **16MB**, PSRAM **OPI PSRAM**, partições **Huge APP** e **USB CDC On Boot: Enabled**.
4. Escolha a porta COM do ESP e grave. Se a porta estiver ocupada, feche o Monitor Serial antes de gravar.
5. Conecte o computador/celular ao AP, abra `http://192.168.4.1`, configure o Wi-Fi local e salve.
6. O código do emissor já vinculado é preservado na NVS. Um código novo é gerado apenas se não houver identidade salva. Vincule-o à fila em Senhas e atendimento no Studio.

## Configurações incluídas

- Dez entradas físicas configuráveis: GPIO, ação e, para chamada, operador/guichê obtido do servidor. O firmware espelha as ações locais do Android: emitir normal/preferencial, chamar próxima, repetir chamada, atualizar estado, reconectar impressora, teste de impressão, reimprimir pareamento, abrir configurações e limpar cache (no ESP, informa que não há cache de mídia).
- Impressão: tamanho do texto da senha (1–8), margem esquerda (dots), avanço de papel até o corte e cabeçalho. O rodapé configurado na fila vem do servidor junto ao spool.
- A impressão da senha é registrada no spool; chamadas feitas sem impressora conectada não são impressas retroativamente quando ela for conectada. Identificadores impressos e cursor são persistidos para evitar duplicatas após reinicialização.
- Chamadas usam a identidade separada de terminal chamador do MDI. Gere o segundo código na interface, vincule-o em Terminais no Studio e habilite o modo “Chamar senhas”. Cada botão de chamada exige operador/guichê associado.

## Impressora USB / ESC-POS

O ESP32-S3 funciona como USB Host OTG para impressoras ESC/POS USB que exponham endpoint bulk OUT. O firmware procura interfaces de classe Printer e também dispositivos Epson compatíveis. Ele envia texto CP1252, comando de corte e o formato de comprovante usado pelo Android; a página local oferece teste e reimpressão do código de pareamento. Um código recém-gerado pode ser impresso automaticamente uma vez enquanto ainda válido.

**A ligação física depende da placa/carrier, não apenas do módulo ESP32-S3.** A porta OTG precisa estar roteada para USB Host e fornecer VBUS de 5 V com corrente suficiente para a impressora. Muitos carriers precisam de fonte/controle VBUS externo; não alimente impressora térmica pelo pino 5 V do ESP sem confirmar a especificação elétrica. Use fonte adequada para a impressora, terra comum e cabo OTG correto. Não conecte impressora e computador à mesma porta USB simultaneamente.

Antes de validar corte e caracteres, confirme fabricante/modelo da impressora, largura do papel (58 ou 80 mm), comando de corte suportado e modelo/foto da placa carrier. A implementação atual usa papel de 80 mm (576 dots), como o preset Android. Suporte a impressora não ESC/POS, USB CDC/serial ou outro protocolo não é presumido.

## GPIO e segurança

Padrão: GPIO 4 (normal), 5 (preferencial), 6 (chamar). Botões ligam GPIO ao GND, com `INPUT_PULLUP` e debounce. Confira o pinout da sua placa antes da fiação; GPIOs de USB, boot e barramento flash/PSRAM são bloqueados na interface, mas isso não substitui a documentação do carrier.

O AP local usa senha inicial conhecida: troque-a no código antes de instalar em cliente. O token permanente fica na NVS e nunca é exibido na interface ou no log serial. Não clone tokens entre aparelhos. HTTPS valida a cadeia com a raiz GTS Root R4 observada para `mdi.360bh.com.br`; revise a CA se o servidor trocar de cadeia.

## Contratos usados (servidor sem alterações)

- `POST /api/public/emitter/register` e `GET /api/public/emitter/status` para identidade/código do emissor.
- `POST /api/public/queue/issue` para emissão e `GET /api/public/queue/print-spool` para impressão de chamadas elegíveis.
- `POST /api/public/player/register`, `POST /api/public/player/status`, `GET /api/public/queue/operators` e `POST /api/public/queue/call` para o modo chamador, usando uma identidade de terminal separada.

## Verificação e limites desta entrega

O sketch deve compilar para ESP32-S3-N16R8 e a lógica ESC/POS é comparada ao construtor Android em modo somente leitura. Isso não comprova enumeração USB, alimentação VBUS, impressão ou corte no hardware: a placa e a impressora ainda precisam ser testadas fisicamente juntas. Se houver mais de um setor de emissão ativo na fila, o endpoint atual pode exigir um `sectorId`; nesse cenário a emissão precisa ser testada com a configuração de fila correspondente.
