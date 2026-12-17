% Monta dois diagramas no Simulink:
%   spin_planta.slx   - ESC + motor + prato em malha aberta (degraus de throttle)
%   spin_controle.slx - a mesma planta com perfil, feedforward e PI com anti-windup
% Requer apenas o Simulink. Uso: abra a pasta matlab/ e rode criar_modelos
% ATENCAO: os parametros abaixo sao ESTIMATIVAS ate o ensaio real.

clear; clc

%% ---------- planta (o motor "de verdade" na simulacao) ----------
curva_u   = [0 2 4 8 12 16 20 25 30 35 40];    % throttle (%)
curva_rpm = [0 0 950 1950 2950 3950 4950 6200 7450 8700 9950];  % RPM
tau = 0.47;          % constante de tempo (s)
L   = 0.02;          % atraso (s)
atrito = 700;          % RPM perdidos por atrito extra, ex.: vedacao do vacuo
ruido_rpm = 10;      % desvio padrao do ruido de medida

%% ---------- modelo conhecido pelo controlador ----------
% De proposito diferente da planta, para o PI ter erro a corrigir.
m_u   = [0 2 4 8 12 16 20 25 30 35 40];
m_rpm = [0 1 1056 2112 3168 4224 5280 6600 7920 9240 10560];  % ideal: 264 RPM/% (1100 Kv, 24 V)
m_tau = 0.38;
m_L   = 0.02;
m_K   = 264;         % RPM por %

%% ---------- perfil desejado ----------
rpm_alvo = 6000;     % RPM
acel     = 5000;     % RPM/s
desac    = 1000;     % RPM/s
patamar  = 6;       % s

%% ---------- controlador (IMC, depois amortecido) ----------
Ts  = 0.005;         % periodo do controle no ESP32 (s)
tc  = 0.08;          % constante de tempo desejada em malha fechada (s)
Kp0 = m_tau / (m_K * (tc + m_L));   % %/RPM (regra IMC)
Kp  = 1.5 * Kp0;                    % ressintonia para nao passar do alvo
Ki  = 0.25 * Kp0 / m_tau;           % %/(RPM.s)
atraso_ref = m_L + Ts;              % atraso da referencia vista pelo PI (s)
Kaw = 1 / m_tau;                    % anti-windup (1/s)
u_max = 40;                         % limite de throttle (%)
passo_dshot = 100 / 1999;           % resolucao do throttle (%)

t_sobe  = rpm_alvo / acel;
t_desce = rpm_alvo / desac;
p_t = [0 1 1+t_sobe 1+t_sobe+patamar 1+t_sobe+patamar+t_desce];
p_r = [0 0 rpm_alvo rpm_alvo 0];
p_a = [0 acel 0 -desac 0];           % aceleracao em cada trecho
t_fim = p_t(end) + 2;

seq = [0 4 6 8 12 16 20 25 20 16 12 8 6 4 0];   % degraus do ensaio
seq_t = [0 1:3:3*(numel(seq)-1)];

%% ========== modelo 1: planta em malha aberta ==========
m = novo_modelo("spin_planta", seq_t(end) + 3);
bloco(m, "simulink/Sources/Clock", "Tempo");
tabela(m, "Degraus de throttle", seq_t, seq, "Flat");
criar_planta(m);
bloco(m, "simulink/Sinks/Scope", "Throttle (%)");
bloco(m, "simulink/Sinks/Scope", "RPM");
ligar(m, "Tempo", "Degraus de throttle");
ligar(m, "Degraus de throttle", "ESC+Motor+Prato");
ligar(m, "Degraus de throttle", "Throttle (%)");
ligar(m, "ESC+Motor+Prato", "RPM");
finalizar(m);

%% ========== modelo 2: malha fechada ==========
m = novo_modelo("spin_controle", t_fim);
bloco(m, "simulink/Sources/Clock", "Tempo");
tabela(m, "Perfil RPM", p_t, p_r, "Linear point-slope");
tabela(m, "Aceleracao do perfil", p_t, p_a, "Flat");
ganho(m, "tau modelo", "m_tau");
soma(m, "RPM antecipado", "++");
tabela(m, "Feedforward (curva inversa)", m_rpm, m_u, "Linear point-slope");

bloco(m, "simulink/Discrete/Zero-Order Hold", "Amostra RPM", "SampleTime", "Ts");
soma(m, "Erro", "+-");
bloco(m, "simulink/Continuous/Transport Delay", "Atraso da referencia", ...
    "DelayTime", "atraso_ref");
ganho(m, "Kp", "Kp");
ganho(m, "Ki", "Ki");
soma(m, "Entrada integrador", "++");
bloco(m, "simulink/Discrete/Discrete-Time Integrator", "Integrador", ...
    "SampleTime", "Ts");
soma(m, "FF+P+I", "+++");
bloco(m, "simulink/Discontinuities/Saturation", "Limite throttle", ...
    "UpperLimit", "u_max", "LowerLimit", "0");
soma(m, "Excesso", "+-");
ganho(m, "Anti-windup", "Kaw");
bloco(m, "simulink/Discrete/Zero-Order Hold", "Saida a cada Ts", "SampleTime", "Ts");
bloco(m, "simulink/Discontinuities/Quantizer", "Passo DShot", ...
    "QuantizationInterval", "passo_dshot");
criar_planta(m);
bloco(m, "simulink/Signal Routing/Mux", "Mux", "Inputs", "2");
bloco(m, "simulink/Sinks/Scope", "RPM: pedido x medido");
bloco(m, "simulink/Sinks/Scope", "Throttle (%)");
bloco(m, "simulink/Sinks/Scope", "Erro (RPM)");

ligar(m, "Tempo", "Perfil RPM");
ligar(m, "Tempo", "Aceleracao do perfil");
ligar(m, "Aceleracao do perfil", "tau modelo");
ligar(m, "Perfil RPM", "RPM antecipado", 1);
ligar(m, "tau modelo", "RPM antecipado", 2);
ligar(m, "RPM antecipado", "Feedforward (curva inversa)");

ligar(m, "Perfil RPM", "Atraso da referencia");
ligar(m, "Atraso da referencia", "Erro", 1);
ligar(m, "Amostra RPM", "Erro", 2);
ligar(m, "Erro", "Kp");
ligar(m, "Erro", "Ki");
ligar(m, "Ki", "Entrada integrador", 1);
ligar(m, "Anti-windup", "Entrada integrador", 2);
ligar(m, "Entrada integrador", "Integrador");

ligar(m, "Feedforward (curva inversa)", "FF+P+I", 1);
ligar(m, "Kp", "FF+P+I", 2);
ligar(m, "Integrador", "FF+P+I", 3);
ligar(m, "FF+P+I", "Limite throttle");
ligar(m, "Limite throttle", "Excesso", 1);
ligar(m, "FF+P+I", "Excesso", 2);
ligar(m, "Excesso", "Anti-windup");

ligar(m, "Limite throttle", "Saida a cada Ts");
ligar(m, "Saida a cada Ts", "Passo DShot");
ligar(m, "Passo DShot", "ESC+Motor+Prato");
ligar(m, "ESC+Motor+Prato", "Amostra RPM");

ligar(m, "Perfil RPM", "Mux", 1);
ligar(m, "ESC+Motor+Prato", "Mux", 2);
ligar(m, "Mux", "RPM: pedido x medido");
ligar(m, "Passo DShot", "Throttle (%)");
ligar(m, "Erro", "Erro (RPM)");
finalizar(m);

%% ---------- roda as duas simulacoes e mostra os graficos ----------
for nome = ["spin_planta" "spin_controle"]
    sim(nome);
    escopos = find_system(nome, "BlockType", "Scope");
    for i = 1:numel(escopos), open_system(escopos{i}); end
end

%% ========== funcoes ==========
function m = novo_modelo(nome, t_fim)
if bdIsLoaded(nome), close_system(nome, 0); end
new_system(nome);
open_system(nome);
set_param(nome, "StopTime", num2str(t_fim), "MaxStep", "0.002");
m = nome;
end

function bloco(sistema, origem, nome, varargin)
add_block(origem, sistema + "/" + nome, varargin{:});
end

function ganho(sistema, nome, valor)
bloco(sistema, "simulink/Math Operations/Gain", nome, "Gain", valor);
end

function soma(sistema, nome, sinais)
bloco(sistema, "simulink/Math Operations/Sum", nome, "Inputs", sinais);
end

function tabela(sistema, nome, x, y, metodo)
bloco(sistema, "simulink/Lookup Tables/1-D Lookup Table", nome, ...
    "BreakpointsForDimension1", mat2str(x), "Table", mat2str(y), ...
    "InterpMethod", metodo, "ExtrapMethod", "Clip");
end

function ligar(sistema, de, para, porta)
if nargin < 4, porta = 1; end
add_line(sistema, de + "/1", para + "/" + porta, "autorouting", "on");
end

% Subsistema: atraso -> curva estatica -> 1a ordem -> ruido
function criar_planta(m)
s = m + "/ESC+Motor+Prato";
add_block("simulink/Ports & Subsystems/Subsystem", s);
Simulink.SubSystem.deleteContents(s);
bloco(s, "simulink/Sources/In1", "throttle");
bloco(s, "simulink/Continuous/Transport Delay", "Atraso L", "DelayTime", "L");
tabela(s, "Curva estatica", evalin("base", "curva_u"), ...
    evalin("base", "curva_rpm"), "Linear point-slope");
bloco(s, "simulink/Sources/Constant", "Atrito", "Value", "atrito");
soma(s, "Menos atrito", "+-");
bloco(s, "simulink/Discontinuities/Saturation", "Nao gira ao contrario", ...
    "LowerLimit", "0", "UpperLimit", "inf");
bloco(s, "simulink/Continuous/Transfer Fcn", "Inercia (tau)", ...
    "Numerator", "[1]", "Denominator", "[tau 1]");
bloco(s, "simulink/Sources/Random Number", "Ruido", ...
    "Variance", "ruido_rpm^2", "SampleTime", "0.005");
soma(s, "RPM + ruido", "++");
bloco(s, "simulink/Sinks/Out1", "rpm");
ligar(s, "throttle", "Atraso L");
ligar(s, "Atraso L", "Curva estatica");
ligar(s, "Curva estatica", "Menos atrito", 1);
ligar(s, "Atrito", "Menos atrito", 2);
ligar(s, "Menos atrito", "Nao gira ao contrario");
ligar(s, "Nao gira ao contrario", "Inercia (tau)");
ligar(s, "Inercia (tau)", "RPM + ruido", 1);
ligar(s, "Ruido", "RPM + ruido", 2);
ligar(s, "RPM + ruido", "rpm");
Simulink.BlockDiagram.arrangeSystem(s);
end

function finalizar(m)
Simulink.BlockDiagram.arrangeSystem(m);
save_system(m);
end
