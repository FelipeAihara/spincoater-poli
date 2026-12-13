function arquivo = capturar_ensaio(porta, ensaio, arquivo)
%CAPTURAR_ENSAIO Roda um ensaio no ESP32 (identificacao_dshot.ino) e grava o CSV.
%   capturar_ensaio("COM5", "s")   % ensaio A (ajuste)
%   capturar_ensaio("COM5", "v")   % ensaio B (validacao)
% Feche o Serial Monitor antes. Use serialportlist para achar a porta.
% A janela PARAR envia a parada imediata. Em emergencia, desligue a fonte.

arguments
    porta (1,1) string
    ensaio (1,1) string {mustBeMember(ensaio, ["s","v"])} = "s"
    arquivo (1,1) string = "ensaio_" + ensaio + "_" + ...
        string(datetime("now", "Format", "yyyyMMdd_HHmmss")) + ".csv"
end

sp = serialport(porta, 115200, "Timeout", 2);
configureTerminator(sp, "LF");

fig = uifigure("Name", "Ensaio", "Position", [200 200 260 120]);
uibutton(fig, "Text", "PARAR", "FontSize", 28, "BackgroundColor", [0.9 0.2 0.2], ...
    "Position", [20 20 220 80], "ButtonPushedFcn", @(~,~) write(sp, "p", "char"));
limpeza = onCleanup(@() encerrar(sp, fig));   % tambem vale para Ctrl+C

fprintf("Porta aberta. Se nada aparecer, aperte EN no ESP32.\n");
fprintf("Ligue a fonte quando aparecer 'Aguardando o ESC'.\n");
esperarLinha(sp, "# Pronto", 60);

input("Tampa fechada? Enter para iniciar (Ctrl+C cancela). ", "s");
flush(sp);
writeline(sp, ensaio);

fid = fopen(arquivo, "w");
assert(fid > 0, "Nao foi possivel criar %s", arquivo);
fechar = onCleanup(@() fclose(fid));
fprintf(fid, "t_us,throttle,erpm,ok\n");

n = 0;
ultima = tic;
while true
    drawnow limitrate
    linha = readline(sp);
    if isempty(linha)
        assert(toc(ultima) < 5, "O ESP32 parou de enviar dados.");
        continue
    end
    ultima = tic;
    linha = strip(linha);
    if startsWith(linha, "#")
        disp(linha)
        if contains(linha, "FIM") || contains(linha, "ABORTADO"), break, end
    elseif ~isempty(regexp(linha, "^\d+,[\d.]+,\d+,[01]$", "once"))
        fprintf(fid, "%s\n", linha);
        n = n + 1;
    end
end
fprintf("%d amostras gravadas em %s\n", n, arquivo);
end

function esperarLinha(sp, texto, limite)
t = tic;
while toc(t) < limite
    linha = readline(sp);
    if isempty(linha), continue, end
    disp(strip(linha))
    if contains(linha, texto), return, end
end
error("Nao recebi '%s' em %d s.", texto, limite);
end

function encerrar(sp, fig)
try, write(sp, "p", "char"); catch, end
if isvalid(fig), delete(fig); end
delete(sp);
end
