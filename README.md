# Color Filter Standalone (`cfilter.elf`)

Payload separado para aplicar o **Color filter** (os 11 presets de cor do VI-Patch / Leonida Enhanced
Edition) no GTA VI (PPSA38500, jogo 01.002.001, PS5 FW 13.60) **sem depender das rows "Unlock hidden
settings"** — a memória que o LPZ-Framegen ocupa — e por isso **sem precisar rebuildar/patchar o
Leonida Enhanced Edition (LEE) a cada update**.

- Fonte: `/home/igor/sysadmin/ps5-cfilter/` (`cfilter.c`, `colorfilter.h`, `Makefile`, `peek.c`)
- Slot no console: `/data/pldmgr/payloads/local/cfilter/cfilter.elf` (+ `meta.json`)
- ELF instalado: 136.760 B, sha256 `f263a23bb396000bfd4090f1574ce2656540a768b1af9263590e32ec85945dfb`
- Config: `/data/cfilter/colorfilter.txt` (fallback: `/data/leonida-ee/colorfilter.txt`, depois `/data/vi-patch/colorfilter.txt`)
- Log: `/data/cfilter/payload.log` (a sessão anterior vira `payload.log.1` a cada start)
- Relacionados no console: LEE 1.1.0 oficial em `local/leonida-ee/leonida-ee.elf`; autoload com
  `local/cfilter` logo após `local/leonida-ee` (backup `/data/pldmgr/autoload.txt.bak-20261218-cfilter`).

## Por que existe

1. O Color filter do VI-Patch/LEE, como vem de fábrica, só roda se as rows escondidas
   (`vip_color_filter` / `vip_filter_strength`) existirem: `cf_tick` testa
   `row_here(0x9EC9960, joaat("vip_color_filter"))` e `row_here(0x9EC99B0, joaat("vip_filter_strength"))`.
   Essas rows são criadas pelo grupo **"Unlock hidden settings"**, que escreve no rabo do segmento RO do
   eboot (`0x9EC96D0..`), exatamente onde o **LPZ-Framegen 2.0.0** põe o blob dele
   (`RVA 0x9EC8EC0..0x9ECA7AB`). Ligar Unlock com LPZ = colisão: o LPZ loga
   `pad: area 0xa2c8ec0 em uso por outro patch` / `area do blob indisponivel; nada injetado` e fica a 30 FPS.
2. Com `Unlock hidden settings=0` (config atual) e/ou com o LEE detectando o blob do LPZ (`tab_area`
   "foreign"), o grupo é deixado de fora → as rows não existem → o `cf_tick` do LEE fica inerte.
3. O filtro em si **não é patch de código**: é só escrita de dados no *override slot* de timecycle do
   jogo (índice de um modifier + força + byte on). Um payload pequeno (sem bloco de memória próprio)
   consegue fazer isso de forma independente — é o `cfilter.elf`. Desde a 1.1.0 ele também instala o
   **hook anti-flash** do LEE (issue #206), a única escrita em código: uma cave de 108 B e um `jmp` no
   site `0xA72810`, descritos abaixo.

## Como o jogo aplica a cor (GTA VI 01.002.001, eboot base `0x400000`)

Endereços = RVA somado a `g_base` (`0x400000`). Constantes em `colorfilter.h`:

| Coisa | RVA | Tamanho | Nota |
|---|---|---|---|
| `CF_MODS_PTR` | `0xD797170` | u64 | ponteiro para o array de ponteiros de modifier (índice = o que o override slot aceita) |
| `CF_MODS_N` | `0xD797178` | u16 | quantidade (≈ 4590) |
| `CF_DICT_PTR` | `0xD797188` | u64 | dicionário ordenado: entradas de 16 B `{u32 joaat(nome), u32, u64 modifier}` |
| `CF_DICT_N` | `0xD797190` | u16 | quantidade de entradas do dicionário |
| `CF_OV_IDX` | `0xD79C5A4` | i32 | índice do modifier no override slot (aplicado todo quadro) |
| `CF_OV_STR` | `0xD79C5A8` | f32 | força 0..1 |
| `CF_OV_ON` | `0xD79C5AC` | u8 | 1 = aplica `CF_OV_IDX` com `CF_OV_STR`; 0 = nenhum |

O payload nunca escreve na tabela do jogo; só lê a tabela/dicionário (para achar o índice do preset) e
escreve os 12 bytes do override slot (ordem: índice, força, on por último; ao desligar, on=0 primeiro).
O jogo também usa esse slot para efeitos próprios: quando encontra o slot ocupado com índice de outro
(`on==1 && idx>=0` e não é o que escrevemos), o payload **cede** (`CF_YIELDED`) e volta quando o slot
fica livre (`cf_step` em `colorfilter.h`). A única escrita em código é o hook anti-flash abaixo.

### Presets (tabela `CF_PRESETS` em `cfilter.c`, igual à do LEE 1.1.0)

Índice 0 = Off. Os demais:

| # | Nome | Tipo | Hash joaat do modifier (se `CF_GAME`) | Força padrão |
|---|---|---|---|---|
| 1 | Vice Neon | CF_GAME | `0x31ff0742` | 10 |
| 2 | Miami Pink | CF_GAME | `0x1ed22753` | 8 |
| 3 | Mexico Filter | CF_VARS | — | 10 |
| 4 | Golden Hour | CF_GAME | `0xbe2a1262` | 10 |
| 5 | Synthwave | CF_GAME | `0x4c573bf2` | 10 |
| 6 | Noir | CF_GAME | `0x4d59e4ec` | 10 |
| 7 | Old Film | CF_GAME | `0x01057e68` | 10 |
| 8 | Night Vision | CF_GAME | `0xcbb5568a` | 10 |
| 9 | Bleach | CF_VARS | — | 10 |
| 10 | Cold Blue | CF_VARS | — | 10 |
| 11 | Matrix | CF_VARS | — | 10 |

- `CF_GAME`: acha o modifier pelo hash no dicionário (`cf_mod_ptr`) e depois o índice no array
  (`cf_find`). Nada é alocado; funciona com o slot (12 bytes).
- `CF_VARS` (Mexico/Bleach/Cold Blue/Matrix): escreve uma lista `{u32 var, f32 A, f32 B}` num
  modifier "hospedeiro" vazio (`cf_host_find`: primeiro modifier sem params próprios), apontando os
  params para um buffer de 0x100 B em **bss do eboot, RVA `0xE7C7C00`** (`CF_HOST_BUF`; foi o buffer
  que o VI-Patch ≤1.9.1 usava — o LEE usa o bloco próprio `0xE801000`; aqui trocamos para não precisar
  de bloco próprio) e com group `5000`. O hospedeiro então entra pelo override slot como qualquer
  modifier do jogo.

### Hook anti-flash (LEE #206, `asm/cf_apply_own.asm`)

Em cutscene o jogo liga o override slot em 1.0 sem mexer no índice (`0x4D906F2`) e desliga em troca de
cena (`0x4D903E0` / `0x4D90440`): com só o `cf_step` de 100 ms, o preset nosso aparecia na força 1.0
por alguns quadros e sumia até o próximo tick. O `cfilter` 1.1.0 instala o mesmo hook do LEE 1.1.0: o
site `0xA72810` (`cmp byte [CF_OV_ON],1; je 0xA73026`, 13 B originais
`803d959dd20c010f8409080000`) vira `jmp` para uma cave de 108 B em `0x8F69580` (lacre livre do `.text`,
mapa de caves do LEE: `0x8F69580..0x8F6A220`), que aplica `CF_OWN_IDX` com `CF_OWN_STR` todo quadro
enquanto o slot está desligado ou com o nosso índice — o jogo não consegue mais trocar força/índice
entre dois ticks. A cave é a `asm/cf_apply_own.asm` do LEE realocada para `0x8F69580`.

- `CF_OWN_IDX` / `CF_OWN_STR` ficam em **bss livre** (`0xE7C7F10` / `0xE7C7F14`, lacuna
  `0xE7C7F08..0xE7C7F20` do mapa do LEE), **não** dentro da cave: no PS5 o `.text` do jogo é
  *execute-only* (XO); leitura de dados pelo jogo nessa página mata o processo com
  `SYSTEM_XO_VIOLATION` (`0xa0020328`, aparece no MDBG do ShadowMount). A cave só busca instrução; os
  dados vêm do bss.
- O hook é instalado no primeiro preset ativo (`Color filter: apply hook in`), e adotado se uma execução
  anterior do payload já o deixou no lugar (`Color filter: apply hook already in`). Se o site ou a cave
  não estiverem livres (outro payload com hook no mesmo site), loga
  `Color filter: apply hook FAILED ... slot only, as before` e o filtro segue funcionando só pelo
  override slot, como na 1.0.0.
- Se as rows do Unlock aparecerem, o `cfilter` limpa o estado (`CF_OWN_IDX=-1`), põe os 13 bytes
  originais do site de volta (`Color filter: apply hook removed`) e deixa o LEE instalar o hook dele no
  mesmo site.
- O estado é escrito pelo payload via `phys_rw` (força primeiro, índice depois); a cave só lê. Com
  `preset=0`, `CF_OWN_IDX=-1` e a cave volta a seguir o caminho normal do jogo.

### Lógica por ciclo (`cf_tick`, chamado a cada 100 ms)

1. **Detecção de dono:** lê as rows em `0x9EC9960`/`0x9EC99B0` (`row_here(..., joaat("vip_color_filter"))`
   e `"vip_filter_strength"`). Se as rows existem (LEE/VI-Patch com Unlock hidden settings ativo), loga
   `Unlock hidden settings rows are present: ... standing down`, só limpa o que ele mesmo escreveu
   (`cf_step(-1)`) e devolve o site do hook (`cf_own_remove`), sem tocar no resto. Se as rows sumirem,
   volta a assumir.
2. **Descoberta de presets (1x/s, quando o jogo abre):** lê `CF_MODS_N`; espera ficar >0 e estável por
   duas leituras (1 s de diferença), resolve `cf_resolve` para os 11 presets, acha o host
   (`cf_host_find`) e chama `cf_adopt` para retomar um filtro que tenha ficado no slot de uma execução
   anterior. Loga `Color filter: N modifiers, X of 11 presets found, host modifier H`. Se a contagem de
   modifiers mudar depois (rebuild da tabela), re-resolve.
3. **Config (1x/s):** lê `preset`/`strength` do `colorfilter.txt` (formato `chave=valor`; precisa das duas
   chaves; preset >= 12 vira 0; strength >10 vira 10). `strength=0` usa a força padrão do preset;
   `1..10` = 10..100 %. Loga quando muda.
4. **Aplicação (`cf_step`, 100 ms):**
   - `preset=0` ou indisponível → pede off (`want_idx=-1`): se o slot está com um índice que nós
     escrevemos (`CF_APPLYING`), limpa (on=0, idx=-1, str=0). Se o slot está com outra coisa (jogo), não mexe.
   - `preset>0` e achado → força = `cf_strength()/10`; para `CF_VARS`, `cf_host_set()` antes (só quando
     muda o preset/re-resolve). `cf_step` então grava índice/força/on; se o jogo estiver usando o slot,
     cede e retenta.
5. **Hook (`cf_own_sync`, 100 ms):** depois do `cf_step`, sincroniza `CF_OWN_IDX`/`CF_OWN_STR` com o que
   está sendo aplicado (`CF_OWN_IDX=-1` quando off ou em `CF_YIELDED`) e, no primeiro preset ativo,
   instala cave+site.
6. **Logs:** mudanças relevantes (`took back the filter left in the slot`, `the game uses the slot ...`,
   `slot free again`, `override slot not readable / writable`, `apply hook in/already in/FAILED/removed`,
   `GTA VI attached`, `GTA VI closed`).

### Acesso à memória (helpers iguais aos dos payloads)

- `find_gta()`: `sysctl(KERN_PROC_PROC)` + `sceKernelGetAppInfo`, procura `ki_comm == "eboot.bin"` e
  `title_id == "PPSA38500"`.
- `eboot_base(pid)`: `kernel_dynlib_handle(pid, "eboot.bin")` + `kernel_dynlib_mapbase_addr`.
- `proc_cr3(pid)`: `kernel_get_proc` + `KERNEL_OFFSET_PROC_P_VMSPACE` / `KERNEL_OFFSET_VMSPACE_VM_PMAP`
  → `g_cr3` e delta do direct map (`g_dmap`). A cada 1 s compara `proc_cr3(pid) != g_cr3`; se mudou, o
  jogo fechou e o payload volta a esperar (nunca anda pelas page tables de um processo morto).
- `phys_rw(va, buf, n, wr)`: walk de página (`v2p`, 4 níveis) + `kernel_copyin/copyout` em `g_dmap + pa`.
  Lê/escreve VA do jogo em pedaços por página.
- Trava de instância: `bind` UDP em `127.0.0.1:47993` (se outra cópia estiver viva, sai).
  Nome do processo: `cfilter.elf` (`prctl`/`SYS_thr_set_name`).

## Config (`/data/cfilter/colorfilter.txt`)

```
# linhas com # são ignoradas; precisa das duas chaves
preset=1
strength=5
```

- `preset`: 0 = Off, 1..11 (tabela acima).
- `strength`: 0 = força padrão do preset; 1..10 = 10..100 %.
- Relido a cada 1 s — editar por FTP muda ao vivo (próximo ciclo; até ~1 s para o reload).
- Usado no console hoje: `preset=1` (Vice Neon), `strength=5` (50 %).
- Se `/data/cfilter/colorfilter.txt` não existir, tenta `/data/leonida-ee/colorfilter.txt` e depois
  `/data/vi-patch/colorfilter.txt`; se nenhum existir, loga `no colorfilter.txt found: filter off` e fica off.

## Build

```sh
cd /home/igor/sysadmin/ps5-cfilter
make            # usa PS5_PAYLOAD_SDK (default /home/igor/.hermes/cache/scratch/ps5sdk/ps5-payload-sdk)
# saída: cfilter.elf (133.6 KB / 136.760 B). Avisos 'unused function' de cf_ui_update/cf_cfg_format são da header e são inofensivos.
sha256sum cfilter.elf
```

O `Makefile` inclui `$(PS5_PAYLOAD_SDK)/toolchain/prospero.mk` e chama `$(CC) -Wall -Wextra -O2 -o cfilter.elf cfilter.c`.
O SDK no caminho default é apagado quando o scratch fica ocioso; há uma cópia na imagem Docker do build do
LEE (`leonida-ee-build:df-235d574fa9a0`, `/opt/ps5-payload-sdk`, 34 MB). Ou copie para o caminho default:

```sh
mkdir -p ~/.hermes/cache/scratch/ps5sdk
docker run --rm leonida-ee-build:df-235d574fa9a0 tar -C /opt -cf - ps5-payload-sdk \
  | tar -C ~/.hermes/cache/scratch/ps5sdk -xf -
```

ou compile dentro da imagem (o arquivo sai como root; ajuste o dono depois):

```sh
docker run --rm -v /home/igor/sysadmin/ps5-cfilter:/work -w /work leonida-ee-build:df-235d574fa9a0 \
  sh -c 'PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk make'
sudo chown igor:igor cfilter.elf
```

Fontes: `colorfilter.h` veio do LEE 1.1.0 (SoftCastleCode/VI-Patch, GPL-3.0) com **uma** mudança:
`CF_HOST_BUF` de `0xE801000` (bloco próprio do LEE) para `0xE7C7C00` (bss antiga). `cfilter.c` inclui a
tabela de presets, os helpers de processo/memória copiados do LEE 1.1.0/VI-Patch e o hook anti-flash
(`CF_HOOK_CAVE`, a `asm/cf_apply_own.asm` do LEE realocada para `0x8F69580`, com o estado em bss).
O `peek.c` compila com `$(PS5_PAYLOAD_SDK)/bin/prospero-clang -O2 -o peek.elf peek.c`.

## Instalar / atualizar no console (PS5 192.168.100.111, Prospero Manager :7070, pldmgr :8084)

1. Subir o ELF para o slot local:
   ```sh
   curl -s -X POST --data-binary @cfilter.elf \
     "http://192.168.100.111:7070/api/ftp/upload?path=/data/pldmgr/payloads/local/cfilter/cfilter.elf&overwrite=1"
   ```
   (criar a pasta antes com `POST /api/ftp/mkdir {"path":"/data/pldmgr/payloads/local/cfilter"}` se preciso;
   `meta.json` do slot é livre, campos `schema/kind/filename/installed_at/origin/origin_detail`.)
2. Autoload: `/data/pldmgr/autoload.txt` precisa da linha `local/cfilter` (hoje depois de `local/leonida-ee`,
   antes de `local/lpz_framegen`). Editar via `/api/ftp/upload?path=/data/pldmgr/autoload.txt&overwrite=1`.
3. Para aplicar sem reboot: matar o `cfilter.elf` antigo e carregar o novo (ex.: upload temporário em
   `/data/ProsperoMgr/payloads/` via `/api/payloads/upload?name=cfilter.elf`, `/api/payloads/launch {"name":"cfilter.elf"}`,
   depois `/api/ftp/delete` do temporário). O payload é residente e re-anexa sozinho quando o GTA abre.
4. Não precisa reiniciar o LEE nem o LPZ; o `cfilter` não depende deles.

## Verificar

- Log: `GET /api/ftp/download?path=/data/cfilter/payload.log`. Com o jogo aberto deve ter:
  `GTA VI attached: pid N base 0x400000 cr3 ...`, `Color filter: 4590 modifiers, 11 of 11 presets found, host modifier 26`
  e, com preset ativo, `Color filter: apply hook in` (ou `already in` se o payload foi reiniciado com o jogo aberto).
- Leitura direta do override slot e do hook: use o `peek.c` (sonda manual, não é payload de autoload):
  `prospero-clang -O2 -o peek.elf peek.c`; sobe como temp no ProsperoMgr, lança, lê
  `GET /api/ftp/text?path=/data/cfilter/peek.txt` e apaga o temp. Com `preset=1`/`strength=5` e hook ativo deve dar:
  `ov rc=0 idx=3776 str=0.50 on=1`, `cf_site rc=0 bytes=e96b6d4f080f1f4400000f1f00`,
  `cf_cave rc=0 nonzero=108 first=8b058ae9850585c0`, `cf_own rc=0/0 idx=3776 str=0.50` (3776 é o índice
  do modifier do Vice Neon; `idx` varia se a tabela do jogo mudar). Com `preset=0`: `ov ... idx=-1 str=0.00 on=0`
  e `cf_own ... idx=-1` (o hook fica instalado e inerte; o `str` ainda acompanha a row, sem efeito).
  O `peek` também mostra os 5 bytes do site de hook do LPZ (`0x852213b`, só diagnóstico).
- Teste visual: o jogo deve ficar com o grade do preset; `on=0` quando o preset é 0; em cutscene não
  deve mais haver o flash na força cheia.
- Se o jogo cair com `SYSTEM_XO_VIOLATION` (`0xa0020328` no MDBG do ShadowMount), o estado do hook
  (`CF_OWN_IDX/STR`) voltou para a mesma página XO da cave — mantenha-o no bss.
- O log do LEE **não** deve mostrar linha de Color filter (com `Unlock hidden settings=0` e LPZ ativo as
  rows não existem; o `cf_tick` do LEE fica inerte). Se um dia as rows existirem, o cfilter loga
  `Unlock hidden settings rows are present ... standing down` e `apply hook removed`, e o LEE passa a
  cuidar do filtro.

## Limitações e decisões conhecidas

- **Hook anti-flash** é o mesmo do LEE (#206), mas com a cave no `.text` (lacre livre `0x8F69580`,
  também reclamado por CheatRunner/ViceTuner nas listas "ext" do mapa do LEE; se instalar um desses, o
  cfilter vê a cave ocupada e cai para `slot only`) e o estado no bss (`0xE7C7F10`/`0xE7C7F14`). Não usa
  o bloco próprio do LEE. Se o site `0xA72810` já estiver hookado por outro payload, o hook é recusado
  (`apply hook FAILED ... slot only, as before`) e o filtro funciona como na 1.0.0, podendo piscar em
  cutscene.
- **CF_VARS** (Mexico Filter, Bleach, Cold Blue, Matrix) dependem do modifier hospedeiro + buffer em
  `0xE7C7C00`; o caminho foi portado do VI-Patch ≤1.9.1 mas **só o preset 1 (CF_GAME) foi verificado no
  console**; se testar um CF_VARS, confira o log (`host modifier` >=0 e `idx` mudando para o índice do host).
- Endereços fixos do **jogo 01.002.001** e base `0x400000`; update do GTA pode mudar tudo.
- Funciona com `Unlock hidden settings=0` (rows ausentes) — que é o caso com o LPZ. Se um dia as rows
  existirem (Unlock=1 sem LPZ), o cfilter se desliga sozinho e o LEE aplica o filtro pelo
  `colorfilter.txt` dele (o `cfilter` usa primeiro `/data/cfilter/colorfilter.txt`; mantenha os dois iguais
  se mudar o preset).
- O `cfilter` não tem UI no jogo; o ajuste é pelo arquivo `colorfilter.txt`.
- Requer o mesmo ambiente de kernel dos outros payloads (kstuff e os `kernel_*` do SDK).

## Desfazer / tirar

1. Antes de matar o payload com filtro ativo, coloque `preset=0` em `/data/cfilter/colorfilter.txt` e
   espere ~2 s (o `cfilter` limpa o override slot: `on=0`, `idx=-1`, e zera `CF_OWN_IDX`, então nem a
   cave aplica mais nada); se matar direto com `idx>=0`, o jogo continua aplicando o último preset pelo
   slot e pela cave (mesmo que o jogo desligue o slot) até reiniciar. O hook (site `0xA72810` -> cave)
   fica instalado e inerte com `CF_OWN_IDX=-1` até o próximo start do jogo; só é removido sem reiniciar
   quando as rows do Unlock aparecem (standdown).
2. Tirar a linha `local/cfilter` do `/data/pldmgr/autoload.txt` (ou restaurar
   `/data/pldmgr/autoload.txt.bak-20261218-cfilter`), matar o `cfilter.elf` e reiniciar o console (ou só
   o jogo).
3. `/data/cfilter/` pode ficar (config/log) ou ser removido.
4. O LEE 1.1.0 continua official stock no slot `local/leonida-ee`; o LEE 1.0.0 modificado (com o patch
   `rows=1`) está em `~/.hermes/cache/scratch/lpz/backups/leonida-ee-1.0.0-colorfilter-mod.elf`; o
   VI-Patch 1.9.5 local modificado continua no slot `local/vi-patch-colorfilter` (fora do autoload) com
   backup em `~/.hermes/cache/scratch/lpz/backups/`.

## Arquivos e backups relevantes

- `~/.hermes/cache/scratch/lpz/backups/`: `meta-cfilter.json`, `meta-cfilter-1.1.0.json`,
  `cfilter-colorfilter.txt`, `cfilter-1.0.0.elf` (rollback), `autoload_pre_cfilter.txt`,
  `autoload_cfilter.txt`, `leonida-ee-1.1.0-official.elf`, `leonida-ee-1.0.0-colorfilter-mod.elf`,
  `vi-patch-1.9.5-colorfilter-mod.elf`, `vi-patch-1.9.5-colorfilter-radiofix-mod.elf`,
  `vi-patch-1.9.5-colorfilter-radiofix2-mod.elf`.
- Console: `/data/pldmgr/payloads/local/cfilter/` (ELF+meta), `/data/cfilter/` (config+log),
  `/data/pldmgr/autoload.txt` (+ `.bak-20261218-cfilter`), `/data/leonida-ee/` (LEE 1.1.0 + migração do
  VI-Patch: `settings.txt`, `radio/`, `colorfilter.txt`, `payload.log`).
- Ledger de mudanças do sistema: `~/sysadmin/changes.md` (entradas de 2026-12-17/18 sobre VI-Patch,
  LEE e cfilter).
- Obs.: numa primeira abertura do GTA logo após a troca de payloads (18/12 ~09:28) o LPZ abortou com
  `gancho ocupado`; os bytes do site `0x852213b` lidos em seguida estavam originais e na abertura
  seguinte o LPZ rodou normal (XRS 100 %). O hook do cfilter só toca `0xA72810` (fora do site do LPZ);
  causa do ocorrido não foi determinada.
- Obs.: o hook 1.1.0 foi testado ao vivo em 18/12 ~10:08 com o jogo aberto: `apply hook in`, site
  `e96b6d4f080f1f4400000f1f00`, cave 108 B, `CF_OWN_IDX=3776`/`STR=0.50` e ida/volta de preset ao vivo
  (`idx` -1 e 3776). Uma primeira tentativa com o estado dentro da própria cave derrubou o jogo com
  `SYSTEM_XO_VIOLATION` (página XO do `.text`); por isso o estado foi para o bss.
