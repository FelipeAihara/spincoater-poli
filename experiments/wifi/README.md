# wifi

- Código para a validação do Wi-Fi do ESP

## Como testar

1. Grave o `wifi.ino` na NodeMCU-32S pelo Arduino IDE.
2. Abra o Serial Monitor a 115200 baud. Deve aparecer o endereço, normalmente `http://192.168.4.1`.
3. No celular ou no notebook, conecte-se à rede **SpinCoater** (senha `spincoater`).
4. Abra o endereço no navegador.
5. Digite um valor no campo RPM e clique em **Enviar**.
6. Feche o Serial Monitor e abra o **Serial Plotter**, também a 115200 baud.
7. Com a página aberta, afaste-se do ESP aos poucos.

## Resultados esperados

- **Comando chega:** depois de clicar em Enviar, aparece `RPM recebido: <valor>` no Serial Monitor.
- **Dados em tempo real:** o tempo na página aumenta sozinho, de 0,5 em 0,5 s, sem recarregar.
- **Gráfico:** no Serial Plotter, a linha `intervalo_ms` fica estável em torno de 500 ms.
  - Picos isolados, de algumas centenas de ms, são normais.
  - Picos frequentes ou de segundos, ou a linha parando, indicam sinal fraco ou perda de conexão. Anote a distância em que isso começa a acontecer.

