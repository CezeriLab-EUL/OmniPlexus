#
# Output-only formatting shared by both tools. Uses rich for colours and
# boxes when it is installed, and falls back to plain print() when it is
# not (rich is optional; see tools/requirements.txt). Nothing in here asks
# the user anything — that's prompts.py's job. Kept separate so either half
# (asking vs. displaying) can be reused independently.
#

from __future__ import annotations
import sys

try:
    from rich.console import Console
    from rich.panel import Panel
    from rich.table import Table
    from rich.syntax import Syntax

    _HAS_RICH = True
except ImportError:  # rich is optional: fall back to plain text
    _HAS_RICH = False

console = Console() if _HAS_RICH else None


def _plain(text: str = "") -> None:
    """print() that never fails on characters the output encoding can't
    represent (e.g. the warning symbols when output is piped on Windows)."""
    try:
        print(text)
    except UnicodeEncodeError:
        encoding = sys.stdout.encoding or "ascii"
        print(text.encode(encoding, errors="replace").decode(encoding))


def print_header(text: str) -> None:
    """A boxed section header, e.g. for '=== OmniPlexus Manifest Authoring ==='."""
    if _HAS_RICH:
        console.print(Panel(text, style="bold cyan", expand=False))
        return
    lines = text.splitlines() or [""]
    width = max(len(line) for line in lines)
    _plain("+" + "-" * (width + 2) + "+")
    for line in lines:
        _plain(f"| {line.ljust(width)} |")
    _plain("+" + "-" * (width + 2) + "+")


def print_warning(text: str) -> None:
    if _HAS_RICH:
        console.print(f"  [yellow]⚠  WARNING:[/yellow] {text}")
        return
    _plain(f"  ⚠  WARNING: {text}")


def print_error(text: str) -> None:
    if _HAS_RICH:
        console.print(f"  [red]✗  ERROR:[/red] {text}")
        return
    _plain(f"  ✗  ERROR: {text}")


def print_success(text: str) -> None:
    if _HAS_RICH:
        console.print(f"[green]{text}[/green]")
        return
    _plain(text)


def print_note(text: str) -> None:
    """A low-emphasis advisory note (e.g. naming-convention warnings that
    aren't hard errors)."""
    if _HAS_RICH:
        console.print(f"[yellow]  Note: {text}[/yellow]")
        return
    _plain(f"  Note: {text}")


def print_table(title: str, columns: list[str], rows: list[tuple]) -> None:
    """Render a generic table — used for the existing-typeShift listing."""
    if _HAS_RICH:
        table = Table(title=title)
        for col in columns:
            table.add_column(col)
        for row in rows:
            table.add_row(*[str(v) for v in row])
        console.print(table)
        return
    cells = [[str(v) for v in row] for row in rows]
    widths = [len(col) for col in columns]
    for row in cells:
        for i, value in enumerate(row[: len(widths)]):
            widths[i] = max(widths[i], len(value))

    def fmt(values: list[str]) -> str:
        return " | ".join(v.ljust(w) for v, w in zip(values, widths)).rstrip()

    _plain(title)
    _plain(fmt(columns))
    _plain("-+-".join("-" * w for w in widths))
    for row in cells:
        _plain(fmt(row))


def print_running_list(label: str, items: list[str]) -> None:
    """A low-emphasis 'X so far: a, b, c' line."""
    if _HAS_RICH:
        console.print(f"[dim]{label}: {', '.join(items)}[/dim]")
        return
    _plain(f"{label}: {', '.join(items)}")


def print_code(text: str, lexer: str = "text") -> None:
    """Syntax-highlighted code preview for the given rich/pygments lexer
    name (e.g. 'yaml', 'cpp'). Without rich, the code is printed as-is."""
    if _HAS_RICH:
        console.print(Syntax(text, lexer, theme="monokai", background_color="default"))
        return
    _plain(text.rstrip("\n"))


def print_yaml(yaml_text: str) -> None:
    """Syntax-highlighted YAML preview."""
    print_code(yaml_text, "yaml")


def print_cpp(cpp_text: str) -> None:
    """Syntax-highlighted C++ preview."""
    print_code(cpp_text, "cpp")


def print_line(text: str, style: str = "") -> None:
    """Print a single line with an optional rich style (e.g. 'red', 'bold green').
    Used where a message needs a color but doesn't fit the WARNING/ERROR/
    success/note conventions above. Without rich, the style is ignored."""
    if _HAS_RICH:
        if style:
            console.print(f"[{style}]{text}[/{style}]")
        else:
            console.print(text)
        return
    _plain(text)
