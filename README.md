# Dramatic EDitor (`ded`)

Editor de texto cinematográfico em C11 + SDL2 + OpenGL 3.3 + FreeType2, com *syntax highlighting* multi-linguagem, efeitos visuais modulares e modo **Hacker Typer** baseado em código real.

## Dependências

- [SDL2 2.0.9+](https://www.libsdl.org/)
- [FreeType 2.13.0+](https://freetype.org/)
- [GLEW 2.1.0+](https://glew.sourceforge.net/)
- Compilador C11 (`gcc`/`clang`), `make` e `pkg-config`

## Ciclo de Vida (Build, Run, Install, Uninstall)

Os scripts em `scripts/` e o `Makefile` automatizam todas as etapas e permitem executar o `ded` a partir de **qualquer diretório** (fontes e shaders são resolvidos automaticamente via `DED_DATA_DIR`, diretório atual, `<exe>/../share/ded`, `~/.local/share/ded`, `/usr/local/share/ded` ou `/usr/share/ded`).

### Compilar
```bash
./scripts/build.sh
# ou:
make build
```

### Executar localmente
```bash
./scripts/run.sh src/main.c
# ou:
./ded src/main.c
```

### Instalar

- **Nível de usuário (`~/.local/bin/ded` e `~/.local/share/ded`):**
  ```bash
  ./scripts/install.sh --user
  # ou:
  make install-user
  ```
- **Nível de sistema (`/usr/local/bin/ded` e `/usr/local/share/ded`):**
  ```bash
  ./scripts/install.sh --system
  # ou:
  sudo make install
  ```
- **Prefixo personalizado:**
  ```bash
  ./scripts/install.sh --prefix /opt/ded
  ```

### Desinstalar

```bash
./scripts/uninstall.sh --user    # ou: make uninstall-user
./scripts/uninstall.sh --system  # ou: sudo make uninstall
./scripts/uninstall.sh --prefix /opt/ded
```

### Empacotamento `.deb` (Debian/Ubuntu)

Gera um pacote `.deb` pronto para distribuir (com binário em `/usr/bin/ded`, fontes, shaders, ícones `hicolor`, atalho `.desktop` e dependências dinâmicas resolvidas via `dpkg-shlibdeps`):

```bash
# Gera dist/ded_0.1.0_amd64.deb (usa container Debian automaticamente fora do Debian/Ubuntu)
./scripts/package-deb.sh --version 0.1.0
# ou:
make deb

# Opções explícitas:
./scripts/package-deb.sh --podman --image debian:bookworm
./scripts/package-deb.sh --docker --image ubuntu:24.04
./scripts/package-deb.sh --native   # quando executado diretamente em Debian/Ubuntu
```

No Debian/Ubuntu dos colegas, basta instalar com:
```bash
sudo apt install ./ded_0.1.0_amd64.deb
```

### Cross-Compilação e Instalador para Windows (`win64` + NSIS)

Gera o pacote portátil `.zip` (`dist/ded_0.1.0_win64.zip`) **e** o instalador Windows NSIS (`dist/ded_0.1.0_win64_setup.exe`, quando `makensis` está instalado) com `ded.exe` (ícone embutido), DLLs necessárias, `fonts/`, `shaders/`, atalhos no Menu Iniciar/Desktop e desinstalador:

```bash
./scripts/package-win64.sh --version 0.1.0
# ou:
make win64

# Apenas regerar o instalador NSIS a partir de um .zip já compilado:
./scripts/package-win64.sh --installer-only --version 0.1.0
# ou:
make win64-installer
```

## Uso e Recursos

```bash
# Abrir arquivo com detecção automática de linguagem
ded caminho/para/arquivo.py

# Forçar linguagem / listar linguagens suportadas
ded --lang rust arquivo_sem_extensao
ded --list-langs

# Ativar efeitos cinematográficos e ajustar intensidade (0.25..2.0)
ded --fx all --fx-intensity 1.2 src/main.c
ded --fx crt,pulse src/main.c

# Modo Hacker Typer (arquivo único ou diretório de projeto real)
ded --hacker-file src/editor.c --hacker-chunk 4 --fx all
ded --hacker-dir /caminho/para/projeto --hacker-chunk 3 --fx all
```

### Atalhos em Tempo Real
- **Edição padrão:** `Ctrl+S` / `F2` (Salvar) | `Ctrl+Shift+S` / `Shift+F2` (Salvar como) | `Ctrl+F` (Buscar) | `Ctrl+H` (Buscar e substituir — `Enter` substitui, `Ctrl+Enter`/`Alt+A` substitui tudo com 1 `Ctrl+Z`, `Alt+C` case-sensitive) | `Ctrl+Z` (Desfazer) | `Ctrl+Y` / `Ctrl+Shift+Z` (Refazer) | `Ctrl+X` / `Ctrl+C` / `Ctrl+V` (Recortar/Copiar/Colar) | `Ctrl+A` (Selecionar tudo) | `Ctrl+Backspace` / `Ctrl+Delete` (Apagar palavra) | `Tab` / `Shift+Tab` (Indentar/Desindentar) | `Home` inteligente | `PageUp` / `PageDown` | `Alt+Z` (Word Wrap / quebra automática de linha; ou `--wrap [colunas]`) | Mouse (clique, arrastar seleção, duplo-clique palavra, triplo-clique linha, scroll)
- **Editor e Efeitos:** `F1`: Ajuda rápida de atalhos | `Alt+Enter`: Alternar tela cheia (`--fullscreen`) | `Ctrl+Shift+R`: Restaurar configurações padrão (`--reset-config`; preferências salvas automaticamente em `~/.config/ded/config.ini`) | `Alt+M`: Preview renderizado de Markdown (`Esc` volta para edição) | `F3`: Explorador de arquivos (`Ctrl+H` ou `.` mostra/oculta arquivos `.`; `F4` inicia Hacker Typer no arquivo/pasta selecionado; `Shift+F4` inicia no diretório atual; `Esc` fecha) | `F4`: Alternar modo Hacker Typer | `Shift+F4`: Abrir prompt para digitar caminho de arquivo/diretório para o Hacker Typer | `F5`: Recarregar shaders | `F6`: Alternar linguagem
- `F7`: Glitch | `F8`: CRT / Phosphor Glow | `F9`: Pulso de cursor & WPM | `Shift+F9`: Chamas ao digitar (*Power Mode*, inicia desligado; ou `--fx flames`) | `F10`: Transição Decrypt | `F11` / `F12`: Intensidade/Volume -/+ | `Ctrl+M`: Som de máquina de escrever (inicia desligado; use `--sound` para iniciar ligado) | `Alt+S`: Corretor ortográfico (`OFF`/`PT-BR`/`EN-US`/`PT+EN`; ou `--spell pt_BR`) | `Ctrl+.` / `Shift+F7`: Corrigir palavra / Próximo erro ortográfico
- **Modo Hacker Typer:** qualquer tecla imprimível / `Enter` revela o próximo chunk; `Tab` / `Ctrl+N` próximo arquivo; `Ctrl+P` anterior; `Ctrl+[` / `Ctrl+]` tamanho do chunk; `Esc` / `Ctrl+Q` sai.

## Windows MSVC

```console
> .\setup_dependencies.bat
> .\build_msvc.bat
> .\ded.exe src\main.c
```

## Fontes

- Victor Mono: https://rubjo.github.io/victor-mono/
- Iosevka: https://github.com/be5invis/Iosevka
