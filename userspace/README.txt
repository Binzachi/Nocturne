NOCTURNE INITIAL USERSPACE
Scope: genuine initial RAM-root userspace, not a complete OS or permanent login service.
Original implementation: freestanding C23 init, nsh, version and cat. The architecture-specific
entry and syscall instructions are expressed using the explicitly authorized compiler
assembly extension. No imported C library, dynamic interpreter or external userspace.
Native x86-64-v3, LP64, position-independent ELF. Stack guard initialized from the
kernel's initial auxiliary vector. PID 1 owns mounting and power transitions; the
isolated early session has a disposable uid/gid 65534, no supplementary groups and
no_new_privs. No persistent storage is mounted. This identity is not a permanent account
policy. Input contract: bounded ASCII words with literal quoting and escaping;
no expansion, redirection or background jobs. The shell uses
character-at-a-time input only during editing and restores the original terminal
mode before execution. The editor has 1024 printable-byte capacity, bounded
16-entry volatile history, caret movement and insertion/deletion, and command
name and context-aware path completion. Unrepresentable filenames are not
completion candidates; no expansion or persistent history.
ANSI console colors approximate semantic command, data, warning and error roles;
full palette and structured output protocol are not implemented. Noche owns
future graphical rendering and scrollback, not the command interpreter. The version
command is a separate executable, with data from the executing kernel. The cat
command accepts one explicit path and streams its bytes without interpreting them;
it reports open, read, output and close failures. It does not interpret options,
read implicit input or modify a file. It is usable for process and mount inspection. The identity built-in reports the live
process, real and effective user and group IDs, supplementary group count and
no_new_privs state. Common native error numbers retain their numeric identity
and receive consistent explanatory text. The full shell,
service manager, authentication, typography, device discovery, installation and module
runtime acceptance are separate engineering work. No claim of formal acceptance.
The source uses the selected external kernel's documented native ABI. The contract
translation unit checks it against that exact kernel's actual headers and is not linked.
The existing compiled kernel and modules remain untouched; no kernel changes are required
for this initial console attempt. The original typography master is not changed.
Console typography increment: the approved fixed-width source is rasterized at build time
into 12 by 24 pixel monochrome glyphs. The native console supports 256 slots, of which
207 are mapped: printable ASCII, printable Latin-1, 15 line/block characters and the
replacement glyph. The original artwork is not modified. The console session installs
and reads back the bitmap and mapping before dropping privilege. Native console output
and the initial ASCII command grammar remain separate contracts. The early kernel font,
full scalable typography, complete Unicode text processing and other VTs are not changed.
The external host rasterizer adapter and its library are development tools only.
Contextual help increment: a single immutable command catalogue supplies command identity,
argument roles, concise summaries and detailed help. It shares its names with dispatch,
completion and editor presentation; no runtime pointer relocation or external help service
is required. `help` lists topics; `help COMMAND` describes a known command without
executing it. Tab completes a help topic, and cd/ls offer directories while cat offers
pathnames. Unknown topics and excessive help arguments report a diagnostic. External
executables continue to own their argument validation and exit status. This is not a
complete command grammar or output paging implementation.

Text viewer increment: view PATH [TEXT] inspects a readable regular file without
executing its contents as terminal commands. The file is pinned using a path
handle and its type verified before acquiring the read descriptor. The viewer
reads in 4096-byte chunks and assembles one logical line of at most 4096 bytes;
this explicit initial bound keeps literal filtering of nonseekable regular
files bounded in memory. A longer record stops the operation with a diagnostic,
not truncation or a successful result. No whole-file retention or disk spool.
Optional TEXT is one nonempty literal, case-sensitive ASCII argument, including
spaces when quoted or escaped.
The viewer displays only matching lines, their line numbers and the first match
highlighted on each matching line. Tabs expand; other control/non-ASCII bytes
and literal backslashes are escaped. Pagination counts physical display rows,
reserves a control row and uses the current console dimensions at each pause.
Space advances a page, Enter one row, q or Ctrl-C cancels. Cancellation is also
checked before each file read; no background polling. The terminal settings are
restored and verified before normal command input resumes. Pending control keys
are discarded on return. The viewer is forward-only and is not a general command
output capture or full terminal scrollback system. cat retains its original
byte-stream behavior. The full command grammar and Noche remain separate.

Command grammar increment: one lexical scanner supplies raw word spans and
decoded literal arguments to execution, semantic highlighting and completion.
Whitespace outside quotes separates arguments. Single or double quotes group
text and concatenate with adjoining unquoted text. Backslash escapes exactly
the following printable ASCII byte outside single quotes; there are no C-style
escapes or variable/command substitutions. Unquoted | separates pipeline stages; < > & ; and backtick
remain reserved and rejected. Quoted or escaped instances are literal. Dollar
signs are literal. Empty quoted operands are supported; an empty command name,
unclosed quotes, trailing escapes and excessive arguments are rejected before
any command is dispatched. The 1024-byte input and 64-argument bounds remain.
Completion acts at a word end or gap, decodes the prefix, and emits escaped
literal spellings for representable matching names, including ASCII spaces.
It does not replace a suffix beyond the cursor. History retains raw submitted
text. Ctrl-W retains its existing whitespace-based editing behavior.
The status built-in displays the last submitted command result without
replacing it: 0 success, 1 built-in operation failure, 2 invalid usage/syntax,
126 external launch failure, 128 plus the terminating signal, 130 viewer
cancellation. External exit codes are retained. Empty lines leave the result
unchanged. Fatal console/terminal errors retain existing session termination.
No persistent state, kernel change, redirection or background job control is
introduced. Formal engineering acceptance is not established.

Native pipeline increment: the same scanner separates unquoted pipe tokens.
A complete parsed command has at most 64 total argument words and hence a
bounded stage count; each stage has a terminated argv span. Malformed syntax,
empty stages, and disallowed command roles or pipeline arguments are rejected
before a process or pipe is created. The first stage is one of the existing
cat, echo, identity, ls, pwd or version commands. Further stages are filter
TEXT, with a nonempty case-sensitive literal word (quote spaces). This initial
stream contract does not authorize arbitrary external pipeline executables,
interactive viewers, session mutations or power commands as stages. Standalone
external execution retains its existing contract. The catalogue owns stream
eligibility and argument bounds. Completion resets at an actual pipe token.
The pipeline operator uses the engineering color role. Output remains raw
between stages; the final filter escapes unsafe bytes for console presentation
and highlights the first occurrence in each matching logical line. A filter
uses the existing literal match algorithm, one 4096-byte input buffer and one
4096-byte logical line buffer. It rejects oversized lines without truncation.
Unterminated final matching records retain their bytes on intermediate pipes;
a final console record is terminated visually. Zero matches returns success.
A rolling CLOEXEC data pipe connects consecutive children. A separate readiness
channel and explicit-permission gate prevent stage execution until every
child has configured its group, descriptors and signal dispositions. The child
restores the saved mask after foreground handoff and before command execution.
The foreground group receives terminal interrupts; the shell restores its own
foreground group and exact signal mask/disposition after reaping every owned
stage. No background jobs or stopped jobs: unexpected stops trigger termination
and reaping. Launch/ownership failures are reported; uncertain cleanup blocks
continued interaction. The aggregate is the rightmost nonzero stage code, or
zero if all succeed. status retains and shows every stage's actual result,
including not-started/unobserved states on launch failure; reading it does not
replace it. A failed setup or lifecycle transaction reports 126. Full native
functional, boundary, security and optimization verification is outstanding.
