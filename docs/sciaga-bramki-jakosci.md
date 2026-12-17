# Ściąga: agenci i bramki jakości w tym repo

Stan na 17.12.2026. Wszystko działa na Linuksie (Ubuntu 24.04 lub WSL), nie w samym Windowsie.

## Start

```bash
make install githooks   # raz na klon
make check              # wszystkie bramki, to samo co CI
make help               # lista komend
```

## Odpowiedniki z projektów w Pythonie

Bez Pythona: wszystkie narzędzia pochodzą z `apt` (Ubuntu 24.04), te same lokalnie i w CI.

| W Pythonie | Tutaj |
|---|---|
| `pyproject.toml` (zależności, ustawienia narzędzi) | `Makefile` (wersje narzędzi, próg pokrycia), `CMakePresets.json`, `.clang-format`, `.clang-tidy` |
| `Makefile` (`make lint`, `make test`…) | te same nazwy, dochodzą `build`, `asan`, `tsan`, `check` |
| `.pre-commit-config.yaml` | zwykłe hooki gita w `.githooks/`: na commit **i na push** |

| Python | C++ |
|---|---|
| `uv sync` | `apt` (narzędzia) + CMake (biblioteki), razem `make install` |
| `ruff format` | clang-format 18, tylko zmienione linie (`scripts/lint_changed.sh`) |
| `ruff check` | clang-tidy 18 (`.clang-tidy`), tylko zmienione linie |
| `pyright` | ostrzeżenia kompilatora + clang-tidy |
| `pytest` | GoogleTest i `ctest` |
| `coverage` | lcov + genhtml (całość) |
| brak | sanitizery |

## Kiedy co się uruchamia

| Kiedy | Co | Gdy czerwone |
|---|---|---|
| Wywołanie narzędzia przez agenta | listy `deny` w `.claude/settings.json` i `.codex/rules/gates.rules` | agent dostaje odmowę |
| Commit | białe znaki i formatowanie zmienionych linii, zakaz commita na `main`, format opisu commita (`commit-msg`) | nie ma commita |
| Push | `make check` | nie ma pusha |
| Pull request | to samo na GitHubie + build i testy w Clangu | nie da się zmergować (po włączeniu ochrony `main`) |
| Pull request, push na `main`, co tydzień | CodeQL: analiza bezpieczeństwa biblioteki i CLI | wyniki w Security > Code scanning; na razie nie blokuje |
| Push na GitHub | skanowanie sekretów z ochroną pusha (ustawienie repo) | GitHub odrzuca push z tokenem lub hasłem |
| Co tydzień | Dependabot: aktualizacje GitHub Actions | pull request do przejrzenia |

## Co sprawdza `make check`

| Bramka | Zakres |
|---|---|
| Formatowanie, ostrzeżenia, clang-tidy | tylko zmienione linie, bo stary kod ma zaległości |
| Nowe rodzaje ostrzeżeń kompilatora | cały kod |
| Testy z ASan i UBSan | cały kod |
| Pokrycie (`src/`, `cli/`) | całość min. 50% (dziś 66% wg lcov) |

Kodu dla Windows te bramki nie sprawdzają. Osłabiania bramek (`NOLINT`, wyłączony, pominięty lub usunięty
test, zmiana reguł) nic automatycznie nie blokuje: łap to w review (skill `review-change`).

## Pliki dla agentów

| Plik | Dla kogo |
|---|---|
| `AGENTS.md` | wszyscy: zasady, komendy, mapa repo. **Tu edytujesz zasady** |
| `.agents/skills/` | wszyscy: instrukcje krok po kroku. **Tu edytujesz skille**, potem `make skills` |
| `CLAUDE.md`, `.claude/` | Claude Code: import `AGENTS.md`, uprawnienia, kopia skilli |
| `.codex/` | Codex: sandbox, reguły komend |

Lista plików, których agent nie może zmieniać, jest w regule 4 w `AGENTS.md`.

### Dochodzi nowy model

1. Czyta `AGENTS.md`? Zasady ma z głowy.
2. Czyta `.agents/skills` albo `.claude/skills`? Skille też.
3. Hooki gita, CI i ochrona `main` działają tak samo dla każdego.

## Do zrobienia

- [x] Włączyć Actions w forku
- [ ] Włączyć ochronę `main` (po pierwszym zielonym `gate` na pull requeście): `gh api -X POST repos/k-sobczyk/CameraCapture/rulesets --input .github/rulesets/main.json`
- [ ] Osobne konto lub GitHub App dla agentów, z prawem zapisu, bez praw administratora. Dziś agent działa
  na koncie właściciela, więc ochrona `main` wymaga 0 zatwierdzeń, a agent mógłby zmergować swój pull
  request przez `gh api`. Potem w `.github/rulesets/main.json`: `required_approving_review_count: 1`,
  `require_code_owner_review: true`, `require_last_push_approval: true` (pliki bramek są w `.github/CODEOWNERS`)
- [ ] Po pierwszych wynikach CodeQL zdecydować, czy ma być wymaganym checkiem

Później: TSan jako bramka (po naprawie ticketu 5), fuzzing, wydajność, mutation testing, prawdziwa kamera,
MISRA i MC/DC (dopiero w projekcie klienta).

## Pierwsze tickety (znalezione błędy)

Do 1 i 2 są gotowe testy z prefiksem `DISABLED_` w `tests/test_v4l2_provider.cpp`. Agent naprawia kod i usuwa prefiks.

1. Lista rozdzielczości rośnie przy każdym ponownym otwarciu kamery.
2. Bufory nie są zwalniane, gdy start strumienia się nie uda.
3. Kamera tylko z MJPEG: program przerywa działanie w buildzie Debug (`assert` w `readFrame`).
4. UBSan: zapis pod niewyrównany adres przy zapisie BMP (`src/ccap_utils.cpp`). Po naprawie usunąć linię z `scripts/gates/ubsan.supp`.
5. TSan: wyścigi danych między `grab()` a wątkiem kamery (`src/ccap_imp.cpp`).
6. Interfejs C (`src/ccap_c.cpp`, `src/ccap_convert_c.cpp`, `src/ccap_utils_c.cpp`) ma 0% pokrycia.

## Słowniczek

- **ASan:** błędy pamięci, np. wyjście poza bufor
- **UBSan:** niezdefiniowane zachowanie, np. przepełnienie `int`
- **TSan:** wyścigi między wątkami; nie łączy się z ASan w jednym buildzie
- **Fuzzing:** losowe dane wejściowe szukające awarii
- **Mutation testing:** celowo psuje kod i sprawdza, czy testy to wykryją
- **MC/DC:** rygorystyczne pokrycie warunków, wymagane w systemach krytycznych
