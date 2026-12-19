<p align="center"><img src="assets/banner.png" alt="Rayman Origins FPS Unlock" width="100%"></p>

# RaymanFPS v1.1 — Rayman Origins frame rate unlock (1:1)

## Download

**[⬇ Baixar RaymanFPS v1.1 (zip)](https://github.com/Vevo999/Rayman-Origins-Enhanced-Edition-Unlock-FPS/raw/main/releases/RaymanFPS-v1.1.zip)**

[Português](#português) · [English](#english)

---

## Português

Mod em forma de DLL (`version.dll`) que destrava o FPS do **Rayman Origins Enhanced Edition** (Steam, 64 bits) e mantém o jogo **1:1**: a física, os pulos, as animações e a câmera se comportam como a 60 FPS, só que muito mais suaves.

### O que o mod faz
- Destrava o FPS. Por padrão detecta sozinho os Hz do monitor onde o jogo abre (qualquer monitor) e, com V-Sync desligado, fica 5% abaixo para ficar dentro da faixa do G-Sync/FreeSync: 240 Hz = 228 FPS, 165 Hz = 156, 144 Hz = 136.
- Ajusta a lógica do jogo para o novo FPS (passo de tempo 1/FPS, no estilo dos mods de Nioh).
- Corrige o pulo, o pulo na parede, os impulsos e os empurrões de golpes, que eram aplicados "por quadro".
- Corrige animações presas em 60: a pose passa a mudar a cada quadro.
- Corrige freios e suavizações por quadro: câmera, água, escorregadores, vento, vapor e objetos.
- Desliga o V-Sync do jogo para o G-Sync/FreeSync funcionar (opcional).
- Pode carregar outras DLLs junto, como ReShade (opcional).

### Requisitos
- Rayman Origins Enhanced Edition da Steam, versão 64 bits.
- Windows 10/11.

### Instalação
1. Baixe o `.zip` da página [Releases](../../releases) ou a pasta `dist/`.
2. Copie **`version.dll`** e **`RaymanFPS.ini`** para a pasta do jogo, a mesma do `Rayman_Origins_Enhanced_Edition.exe`. No Steam: botão direito no jogo → Gerenciar → Ver arquivos locais.
3. Abra o jogo normalmente.
4. Para conferir, o arquivo `RaymanFPS.log` aparece na pasta do jogo com a linha `RaymanFPS v1.1 | OK: alvo ... FPS`.

### Configuração (`RaymanFPS.ini`)
| Opção | O que faz |
|---|---|
| `TargetFPS` | `0` detecta o monitor (recomendado). Ou um valor fixo: `120`, `144`, `165`... |
| `Enabled` | `0` desliga o mod. |
| `VSync` | `0` desliga o V-Sync do jogo (para G-Sync/FreeSync). `1` deixa o V-Sync normal. |
| `VRRCapPercent` | Com `VSync=0`, o FPS fica esta % abaixo dos Hz do monitor (padrão 5). |
| `VRRCapMargin` | Quadros extras para tirar do limite (padrão 0). |
| `PreciseLimiter` | 1 = limitador preciso (timer de alta resolução, frame pacing estável como RivaTuner/Special K). 0 = limitador original do jogo. |
| `JumpFix` | Correção do pulo. `auto:0.962` foi calibrado comparando com 60 FPS. |
| `SmoothAnim` | `1` deixa as animações suaves, sem travar em 60. |
| `DisableTrail` | `1` esconde o rastro atrás do personagem. |
| `LoadDLLs` | DLLs extras para carregar, separadas por `;`. |
| `[Fields]` | Ajustes por parâmetro do jogo, explicados dentro do ini. |

### ReShade
O jogo usa Direct3D 9, então o ReShade precisa ser instalado como **DirectX 9**. Ele vira um `d3d9.dll` na pasta do jogo, um nome diferente do `version.dll` do mod, e os dois funcionam juntos.

**Se o instalador do ReShade reclamar de conflito de arquivo:** quase sempre já existe um `d3d9.dll` antigo na pasta, deixado por outro mod (por exemplo um wrapper de 32 bits, que nem carrega neste jogo de 64 bits). Renomeie esse `d3d9.dll` (e o `d3d9.ini` dele) para `.bak` e instale o ReShade de novo.

**Alternativa (carregar pelo mod):** renomeie o `d3d9.dll` do ReShade para `ReShade64.dll`, deixe-o na pasta do jogo e coloque no ini `LoadDLLs=ReShade64.dll`. O `ReShade.ini` e os shaders continuam na pasta do jogo. Use esse caminho só se o normal não funcionar.

### Desinstalar
Apague `version.dll` e `RaymanFPS.ini` da pasta do jogo. O mod não altera nenhum arquivo original.

### Problemas conhecidos
- O mod foi feito para o exe atual da Steam. Se o jogo for atualizado e o mod não reconhecer o código, ele não altera nada e grava o motivo no log.
- `LiveDebug=1` (só para depuração) pode fazer o jogo fechar.
- Se algum objeto parecer rápido ou lento demais, comente a linha dele em `[Fields]` e abra uma issue.

### Compilar
```
x86_64-w64-mingw32-gcc -O2 -Wall -shared -s -o version.dll src/raymanfps.c src/version.def -static-libgcc -lwinmm
```

---

## English

A DLL mod (`version.dll`) that unlocks the frame rate of **Rayman Origins Enhanced Edition** (Steam, 64-bit) and keeps the game **1:1**: physics, jumps, animations and camera behave like at 60 FPS, just much smoother.

### What it does
- Unlocks the frame rate. By default it detects the refresh rate of the monitor the game opens on (any monitor) and, with V-Sync off, caps 5% below it to stay inside the G-Sync/FreeSync range: 240 Hz = 228 FPS, 165 Hz = 156, 144 Hz = 136.
- Runs the game logic at the new rate (time step 1/FPS, in the style of the Nioh FPS mods).
- Fixes jump, wall jump, impulses and hit pushes, which were applied "per tick".
- Fixes animations stuck at 60: poses now update every frame.
- Fixes per-tick damping and smoothing: camera, water, water slides, wind, steam and objects.
- Turns the game's V-Sync off so G-Sync/FreeSync works (optional).
- Can chain-load other DLLs such as ReShade (optional).

### Requirements
- Rayman Origins Enhanced Edition on Steam, 64-bit build.
- Windows 10/11.

### Installation
1. Download the `.zip` from [Releases](../../releases), or the `dist/` folder.
2. Copy **`version.dll`** and **`RaymanFPS.ini`** into the game folder, next to `Rayman_Origins_Enhanced_Edition.exe`. In Steam: right-click the game → Manage → Browse local files.
3. Start the game as usual.
4. To check that it works, a `RaymanFPS.log` file appears in the game folder with the line `RaymanFPS v1.1 | OK: alvo ... FPS`.

### Settings (`RaymanFPS.ini`)
| Option | What it does |
|---|---|
| `TargetFPS` | `0` auto-detects the monitor (recommended). Or a fixed value: `120`, `144`, `165`... |
| `Enabled` | `0` turns the mod off. |
| `VSync` | `0` turns the game's V-Sync off (for G-Sync/FreeSync). `1` keeps normal V-Sync. |
| `VRRCapPercent` | With `VSync=0`, the FPS is this % below the monitor Hz (default 5). |
| `VRRCapMargin` | Extra frames to remove from the cap (default 0). |
| `PreciseLimiter` | 1 = precise limiter (high-resolution timer, steady frame pacing like RivaTuner/Special K). 0 = the game's own limiter. |
| `JumpFix` | Jump fix. `auto:0.962` was calibrated against 60 FPS. |
| `SmoothAnim` | `1` makes animations smooth instead of locked to 60. |
| `DisableTrail` | `1` hides the trail behind the character. |
| `LoadDLLs` | Extra DLLs to load, separated by `;`. |
| `[Fields]` | Per game-parameter adjustments, explained inside the ini. |

### ReShade
The game uses Direct3D 9, so install ReShade as **DirectX 9**. It becomes a `d3d9.dll` in the game folder. That name is different from the mod's `version.dll`, so both work together.

**If the ReShade installer reports a file conflict:** there is almost always an old `d3d9.dll` in the folder left by another mod (for example a 32-bit wrapper, which doesn't even load in this 64-bit game). Rename that `d3d9.dll` (and its `d3d9.ini`) to `.bak` and run the ReShade installer again.

**Alternative (load through the mod):** rename ReShade's `d3d9.dll` to `ReShade64.dll`, keep it in the game folder and set `LoadDLLs=ReShade64.dll` in the ini. `ReShade.ini` and the shaders stay in the game folder. Only use this if the normal way doesn't work.

### Uninstall
Delete `version.dll` and `RaymanFPS.ini` from the game folder. The mod does not change any original file.

### Known issues
- The mod targets the current Steam exe. If the game is updated and the mod no longer recognises the code, it changes nothing and logs why.
- `LiveDebug=1` (debugging only) may crash the game.
- If an object looks too fast or too slow, comment out its line in `[Fields]` and open an issue.

### Build
```
x86_64-w64-mingw32-gcc -O2 -Wall -shared -s -o version.dll src/raymanfps.c src/version.def -static-libgcc -lwinmm
```

---

License: MIT. Not affiliated with Ubisoft. No game files are included.
