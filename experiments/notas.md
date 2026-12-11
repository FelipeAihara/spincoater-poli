# notas

- O que eu estava pensando em fazer é algo tipo:
    - aaa
- Cuidado com baixa rotação. Motores brushless sem sensor ficam instáveis em RPM baixo, geralmente abaixo de 1000–1500 RPM, dependendo do motor. Se você precisar de etapas lentas, como um espalhamento a 500 RPM, teste isso cedo.
- Na image.png, a etapa de deposição fica em ~100 RPM por 10 s. Motor brushless sem sensor com DShot dificilmente gira estável nessa rotação, e a telemetria de eRPM também fica ruim. Vale definir:
    - RPM mínimo exigido: se a deposição for estática, com o substrato parado, 0 RPM resolve e o problema desaparece.
    - Faixa de operação: a imagem diz 500–7000 RPM. É isso mesmo? O motor e o ESC alcançam 7000 RPM com a carga real?
- 