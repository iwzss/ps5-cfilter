# Color Filter Standalone (`cfilter`) — payload independente (v1.1.0)

O `cfilter.elf` é um payload **standalone** (não é fork de um repo upstream): aplica
os 11 presets do Color filter do VI-Patch/Leonida Enhanced Edition no GTA VI
(`PPSA38500`, 01.002.001, FW 13.60) **sem depender de `Unlock hidden settings`** —
as rows que o LEE/VI-Patch criam no rabo do RO (`0x9EC96D0..`) colidem com o blob do
LPZ-Framegen 2.0 (`0x9EC8EC0..0x9ECA7AB`) — e sem tocar no ELF do LEE a cada update.

- Fonte: `/home/igor/sysadmin/ps5-cfilter/` (`cfilter.c`, `colorfilter.h`,
  `Makefile`, `peek.c`, `README.md` — o README tem o detalhamento completo).
- Slot: `/data/pldmgr/payloads/local/cfilter/cfilter.elf` (autoload `local/cfilter`,
  depois de `local/leonida-ee`, antes do LPZ). ELF **136.760 B**, sha256
  `f263a23bb396000bfd4090f1574ce2656540a768b1af9263590e32ec85945dfb`.
- Config: `/data/cfilter/colorfilter.txt` (`preset=1`, `strength=5` no console;
  fallback `/data/leonida-ee/colorfilter.txt` → `/data/vi-patch/colorfilter.txt`);
  relido a cada 1 s (muda ao vivo). Log: `/data/cfilter/payload.log`.
- Versão instalada: **1.1.0** (1.0.0 = só override slot; 1.1.0 adiciona o hook
  anti-flash do LEE #206).

## Como funciona (resumo)

- **Filtro = dados, não código**: o jogo aplica o look pelo *override slot* de
  timecycle: `CF_OV_IDX 0xD79C5A4` (i32 índice do modifier), `CF_OV_STR 0xD79C5A8`
  (f32 força 0..1), `CF_OV_ON 0xD79C5AC` (u8). O payload lê a tabela
  (`CF_MODS_PTR/N 0xD797170/8`) e o dicionário (`CF_DICT_PTR/N 0xD797188/90`), acha
  o índice do preset e escreve os 12 bytes (índice, força, on). Se o jogo estiver
  usando o slot (índice de outro), o `cf_step` cede (`CF_YIELDED`) e retenta.
- **Presets** (iguais ao LEE 1.1.0): 0 Off; 1 Vice Neon `0x31ff0742`; 2 Miami Pink
  `0x1ed22753`; 3 Mexico Filter (CF_VARS); 4 Golden Hour `0xbe2a1262`; 5 Synthwave
  `0x4c573bf2`; 6 Noir `0x4d59e4ec`; 7 Old Film `0x01057e68`; 8 Night Vision
  `0xcbb5568a`; 9 Bleach (CF_VARS); 10 Cold Blue (CF_VARS); 11 Matrix (CF_VARS).
  Os `CF_VARS` usam um modifier hospedeiro (o primeiro modifier vazio) com params
  em bss do eboot `0xE7C7C00` (`CF_HOST_BUF`; era o buffer do VI-Patch ≤1.9.1, o
  LEE usa o bloco próprio `0xE801000`).
- **Hook anti-flash (LEE #206)**: em cutscene o jogo liga o slot em 1.0
  (`0x4D906F2`) e desliga em troca de cena (`0x4D903E0/440`), o que pisca o filtro
  entre os ticks de 100 ms. `cfilter` 1.1.0 põe `jmp` no site `0xA72810` (13 B
  originais `803d959dd20c010f8409080000`) para uma cave de 108 B em `0x8F69580`
  (`.text`; o estado `CF_OWN_IDX/CF_OWN_STR` fica em bss `0xE7C7F10/0xE7C7F14`,
  nunca na página da cave, que é execute-only). Se o site/cave estiverem ocupados
  (CheatRunner/ViceTuner reclamam esse lacre), cai para `slot only`
  (`Color filter: apply hook FAILED ...`). Se as rows do Unlock aparecerem, o
  `cfilter` se desliga (`standing down`, remove o hook) e o LEE assume.
- Trava de instância: UDP `127.0.0.1:47993`; thread/processo `cfilter.elf`.
- Não usa bloco de memória próprio (só 12 B do slot, 1 cave 108 B, 8 B de estado).

## Build

```sh
cd /home/igor/sysadmin/ps5-cfilter
PS5_PAYLOAD_SDK=/caminho/ps5-payload-sdk make   # ou ajustar o default no Makefile
# saída cfilter.elf (136.760 B); avisos 'unused function' da header são inofensivos
```

SDK v0.42: cópia na imagem `leonida-ee-build:df-235d574fa9a0` (`/opt/ps5-payload-sdk`)
ou extrair com `docker run --rm leonida-ee-build:df-235d574fa9a0 tar -C /opt -cf - ps5-payload-sdk | tar -C <dir> -xf -`.
O `peek.c` (sonda de verificação, não é payload de autoload) compila com
`$(PS5_PAYLOAD_SDK)/bin/prospero-clang -O2 -o peek.elf peek.c`.

## Instalar / verificar

- Upload por `POST /api/ftp/upload?path=/data/pldmgr/payloads/local/cfilter/cfilter.elf&overwrite=1`,
  `meta.json` do slot, `local/cfilter` no `/data/pldmgr/autoload.txt` (backup
  `/data/pldmgr/autoload.txt.bak-20261218-cfilter`), matar o `cfilter.elf` antigo e
  relançar (temporário no Prospero, apagar depois) ou reboot.
- Log esperado com o jogo aberto: `GTA VI attached: pid N base 0x400000 cr3 ...`,
  `Color filter: 4590 modifiers, 11 of 11 presets found, host modifier 26`,
  `Color filter: apply hook in` (ou `already in`). No teste de 22/12 (LEE local +
  LPZ 2.0.0-mod5.4): exatamente essas linhas, preset 1/strength 5.
- `peek.elf` (temp) confirma o slot: `ov rc=0 idx=3776 str=0.50 on=1`,
  `cf_site = e96b6d4f080f1f4400000f1f00`, `cf_cave nonzero=108`,
  `cf_own idx=3776 str=0.50`.

## Limites

- Endereços do **GTA VI 01.002.001** (base `0x400000`); update do jogo muda tudo.
- Hook anti-flash compartilha o lacre `0x8F69580` (ext claim de CheatRunner/
  ViceTuner); sem ele o filtro funciona com piscadas em cutscene.
- `CF_VARS` (Mexico, Bleach, Cold Blue, Matrix) dependem do host modifier +
  buffer `0xE7C7C00`; só o preset 1 (`CF_GAME`) foi visto no console.
- Com `Unlock hidden settings=1` (LEE/VI-Patch sem LPZ) o `cfilter` se desliga
  sozinho; o filtro passa a ser controlado pelo LEE (`colorfilter.txt` dele — o
  `cfilter` lê primeiro `/data/cfilter/colorfilter.txt`, mantenha os dois iguais).
- Não tem UI in-game; ajuste só por `colorfilter.txt`.

## Licença e créditos (obrigatório antes de publicar)

- `colorfilter.h` e a tabela de presets vêm do **Leonida Enhanced Edition 1.1.0**
  (`lowbit/leonida-enhanced-edition`, que por sua vez vem do VI-Patch, autoria de
  SoftCastleCode e contribuidores), **GPL-3.0** — a única mudança local é
  `CF_HOST_BUF` `0xE801000` → `0xE7C7C00`.
- `cfilter.c` inclui essa lógica sob a mesma licença (GPL-3.0); os helpers de
  processo/memória seguem o padrão dos payloads do LEE/VI-Patch.
- O texto GPL-3.0 já está copiado em `/home/igor/sysadmin/ps5-cfilter/LICENSE`
  (veio de `third_party/onionhen/LICENSE` do LEE); manter o crédito no README:
  "Color filter logic from VI-Patch / Leonida Enhanced Edition by SoftCastleCode
  and contributors, GPL-3.0".

## Publicar como repo novo (não é fork)

```sh
cd /home/igor/sysadmin/ps5-cfilter
printf '*.elf\npeek.txt\n' > .gitignore
git init -b main
git add cfilter.c colorfilter.h Makefile peek.c README.md FORK_NOTES.md LICENSE .gitignore
git commit -m "Color Filter Standalone 1.1.0"
gh repo create ps5-cfilter --public --description "Standalone Color Filter payload for GTA VI 01.002.001 (no Unlock hidden settings)" --source=. --remote=origin --push
# opcional: anexar o ELF como release
gh release create v1.1.0 cfilter.elf --title "Color Filter Standalone 1.1.0" --notes "sha256 f263a23bb396000bfd4090f1574ce2656540a768b1af9263590e32ec85945dfb"
```

Obs.: o `Makefile` tem default de SDK em `~/.hermes/cache/scratch/ps5sdk/...` (scratch
temporário); no repo público prefira depender de `PS5_PAYLOAD_SDK` no ambiente.
