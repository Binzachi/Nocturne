#include "runtime.h"
#include "nsh-terminal.h"
#include "nsh-view.h"
#include "nsh-pipeline.h"
/* Bounded native ASCII command grammar, independent of console typography. */
enum { COMMAND_LIMIT=1024, ARGUMENT_LIMIT=64, PATH_CAPACITY=4096 };
/* Shell-owned editing. No terminal state is changed while a command executes. */
enum { HISTORY_LIMIT=16, MATCH_DISPLAY_LIMIT=8, MAX_NAME=255 };
struct edit_line { char text[COMMAND_LIMIT+1]; size_t length,cursor; bool rejected; };
struct history_item { char text[COMMAND_LIMIT+1]; size_t length; };
static struct history_item history[HISTORY_LIMIT];
static size_t history_count,history_next;
static struct n_termios saved_terminal;
static bool terminal_active;
static long terminal_ioctl(unsigned request,void *data)
{
    long r;
    do { r=n_call3(N_IOCTL,0,request,N_ARG(data)); } while(r==-N_EINTR);
    return r;
}
static bool same_terminal(const struct n_termios *a,const struct n_termios *b)
{
    if(a->iflag!=b->iflag || a->oflag!=b->oflag || a->cflag!=b->cflag ||
       a->lflag!=b->lflag || a->line!=b->line) return false;
    for(size_t i=0;i<sizeof(a->cc);++i) if(a->cc[i]!=b->cc[i]) return false;
    return true;
}
static long restore_terminal(void)
{
    if(!terminal_active) return 0;
    long r=terminal_ioctl(N_EDIT_TCSETS,&saved_terminal);
    if(r<0) return r;
    struct n_termios check;
    r=terminal_ioctl(N_TCGETS,&check);
    if(r<0) return r;
    if(!same_terminal(&saved_terminal,&check)) return -N_EIO;
    terminal_active=false;
    return 0;
}
static void output(long result)
{
    if(result>=0) return;
    const long restored=restore_terminal();
    if(restored<0) (void)n_error("restore terminal after output failure",restored);
    (void)n_error("console output",result);
    n_exit(125);
}
static void say(const char *text) { output(n_text(1,text)); }
/* ANSI console approximations of the established semantic roles. */
#define COLOR_COMMAND "\033[36m"
#define COLOR_DATA "\033[94m"
#define COLOR_WARNING "\033[33m"
#define COLOR_ERROR "\033[91m"
#define COLOR_SUCCESS "\033[92m"
#define COLOR_OPERATOR "\033[95m"
#define COLOR_RESET "\033[0m"
static void report(const char *operation,long result)
{
    output(n_text(2,COLOR_ERROR)); output(n_error(operation,result)); output(n_text(2,COLOR_RESET));
}
static void usage(const char *text)
{
    output(n_text(2,COLOR_WARNING)); output(n_text(2,text)); output(n_text(2,COLOR_RESET));
}
static bool separator(char ch) { return ch==' ' || ch=='\t'; }
static bool reserved_operator(char ch)
{
    return ch=='|' || ch=='<' || ch=='>' || ch=='&' || ch==';' || ch=='`';
}
enum word_result { WORD_END, WORD_OK, WORD_PIPE, WORD_QUOTE, WORD_ESCAPE, WORD_OPERATOR, WORD_LIMIT, WORD_BYTE };
struct word_span { size_t first,last,length; enum word_result result; };
/* The same scanner decodes a submitted argument, a displayed word or a
 * completion prefix. Spans refer to the original bytes; decoded text contains
 * only the literal argument. A quote may be incomplete while editing, never
 * during execution. No expansion or interpretation of escaped characters. */
static struct word_span scan_word(const char *text,size_t length,size_t start,char *decoded,size_t capacity)
{
    while(start<length && separator(text[start])) ++start;
    struct word_span word={start,start,0,WORD_END};
    if(start==length) return word;
    if(text[start]=='|') { word.last=start+1; word.result=WORD_PIPE; return word; }
    char quote=0;
    if(capacity==0) { word.result=WORD_LIMIT; return word; }
    word.result=WORD_OK;
    size_t i=start;
    while(i<length) {
        char ch=text[i];
        if(quote==0 && separator(ch)) break;
        if(ch=='\\' && quote!='\'') {
            ++i;
            if(i==length) { word.result=WORD_ESCAPE; break; }
            ch=text[i];
        } else if(quote==0 && (ch=='\'' || ch=='"')) {
            quote=ch; ++i; continue;
        } else if(quote!=0 && ch==quote) {
            quote=0; ++i; continue;
        } else if(quote==0 && ch=='|') {
            break;
        } else if(quote==0 && reserved_operator(ch)) {
            word.result=WORD_OPERATOR; ++i; break;
        }
        if((unsigned char)ch<32 || (unsigned char)ch>126) { word.result=WORD_BYTE; ++i; break; }
        if(word.length>=capacity || capacity-word.length<=1) { word.result=WORD_LIMIT; break; }
        decoded[word.length++]=ch;
        ++i;
    }
    word.last=i;
    if(word.result==WORD_OK && quote!=0) word.result=WORD_QUOTE;
    if(word.length<capacity) decoded[word.length]='\0';
    return word;
}
static bool prefix(const char *candidate,const char *part,size_t count)
{
    for(size_t i=0;i<count;++i) if(candidate[i]=='\0' || candidate[i]!=part[i]) return false;
    return true;
}
static void copy_text(char *to,const char *from,size_t count)
{
    for(size_t i=0;i<count;++i) to[i]=from[i];
    to[count]='\0';
}
static void bell(void) { say("\a"); }
static void clear_edit(struct edit_line *line)
{
    line->length=0; line->cursor=0; line->text[0]='\0'; line->rejected=false;
}
static bool replace_text(struct edit_line *line,size_t first,size_t last,const char *text,size_t count)
{
    if(first>last || last>line->length || count>COMMAND_LIMIT-(line->length-(last-first))) return false;
    const size_t tail=line->length-last;
    if(count>last-first) {
        for(size_t i=tail+1;i!=0;--i) line->text[first+count+i-1]=line->text[last+i-1];
    } else {
        for(size_t i=0;i<=tail;++i) line->text[first+count+i]=line->text[last+i];
    }
    for(size_t i=0;i<count;++i) line->text[first+i]=text[i];
    line->length=line->length-(last-first)+count;
    line->cursor=first+count;
    return true;
}
/* One compile-time command catalogue: dispatch, editing, completion and help
 * share command identities and argument roles. Documentation uses offsets into
 * an immutable, exactly-sized character aggregate, not relocated pointers. */
enum argument_role { ARG_NONE, ARG_TOPIC, ARG_PATH, ARG_DIRECTORY, ARG_WORDS };
enum stream_role { STREAM_NONE, STREAM_SOURCE, STREAM_FILTER };
#define COMMAND_CATALOG(X) \
    X(CAT, "cat", " PATH", ARG_PATH, STREAM_SOURCE, 2, 2, "Read an explicit file", \
        "PATH: a readable file, absolute or relative.\nStreams its bytes to the console; no implicit input.\nExample: cat /proc/1/comm\n") \
    X(CD, "cd", " PATH", ARG_DIRECTORY, STREAM_NONE, 2, 2, "Change working directory", \
        "PATH: an accessible directory, absolute or relative.\nChanges this shell's directory only.\nExample: cd /proc\n") \
    X(CLEAR, "clear", "", ARG_NONE, STREAM_NONE, 1, 1, "Clear console", \
        "No arguments. Clears the visible console.\nDoes not discard session command history.\n") \
    X(ECHO, "echo", " [WORDS]", ARG_WORDS, STREAM_SOURCE, 1, 64, "Print words", \
        "WORDS: zero or more literal arguments, including quoted or escaped spaces.\nPrints them with single spaces and a newline.\nExample: echo \"hello Nocturne\"\n") \
    X(EXIT, "exit", "", ARG_NONE, STREAM_NONE, 1, 1, "End session and power off", \
        "No arguments. Ends this session and requests poweroff.\nIn this RAM-root environment exit is a power command.\n") \
    X(FILTER, "filter", " TEXT", ARG_WORDS, STREAM_FILTER, 2, 2, "Select literal matching pipeline lines", \
        "TEXT: one nonempty case-sensitive literal argument. Quote spaces.\nConsumes the preceding pipe; no direct terminal input.\nMatching bytes pass unchanged between stages. Console output escapes\nunsafe bytes and highlights the first match on each line.\n4096 bytes per logical line; longer records fail explicitly.\nNo matches is successful with no output.\nExample: cat /proc/self/status | filter NoNewPrivs\n") \
    X(HELP, "help", " [COMMAND]", ARG_TOPIC, STREAM_NONE, 1, 2, "List commands or describe one", \
        "COMMAND: one known command name, optionally completed with Tab.\nWithout an argument, lists available command topics.\nDoes not execute the named command.\nExample: help cd\n") \
    X(IDENTITY, "identity", "", ARG_NONE, STREAM_SOURCE, 1, 1, "Display live session credentials", \
        "No arguments. Reads process, user and group identities,\nsupplementary group count and NoNewPrivs from the kernel.\n") \
    X(LS, "ls", " [PATH]", ARG_DIRECTORY, STREAM_SOURCE, 1, 2, "List directory entries", \
        "PATH: an accessible directory. Defaults to the current directory.\nLists names; escapes control bytes and backslashes.\nExample: ls /proc\n") \
    X(POWEROFF, "poweroff", "", ARG_NONE, STREAM_NONE, 1, 1, "Controlled poweroff", \
        "No arguments. Ends the session and requests poweroff from init.\nNo persistent volumes are mounted in this environment.\n") \
    X(PWD, "pwd", "", ARG_NONE, STREAM_SOURCE, 1, 1, "Print working directory", \
        "No arguments. Reports the current directory from the kernel.\n") \
    X(REBOOT, "reboot", "", ARG_NONE, STREAM_NONE, 1, 1, "Controlled restart", \
        "No arguments. Ends the session and requests restart from init.\n") \
    X(STATUS, "status", "", ARG_NONE, STREAM_NONE, 1, 1, "Report the last command status", \
        "No arguments. Displays the preceding submitted command result.\n0: success; 1: operation failure; 2: invalid usage or syntax;\n126: launch failure; 128+signal: signalled process; 130: cancellation.\nA pipeline reports every stage and its rightmost nonzero exit code,\nor zero when all succeed. Reading status does not replace it.\n") \
    X(VERSION, "version", "", ARG_NONE, STREAM_SOURCE, 1, 1, "Report the running kernel identity", \
        "No arguments. Executes the native identity utility.\nReports the running kernel release and architecture.\n") \
    X(VIEW, "view", " PATH [TEXT]", ARG_PATH, STREAM_NONE, 2, 3, "Page or search a text file", \
        "PATH: readable regular file, including regular process information files.\nTEXT: optional nonempty case-sensitive literal argument; quote spaces.\nShows matching lines and their numbers.\nSpace: next page. Enter: next row. q or Ctrl-C: cancel.\n4096 bytes per logical line; longer records stop with an error.\nTabs expand; other control and non-ASCII bytes are escaped.\nForward-only; input during viewing is reserved for viewer controls.\nExample: view /proc/self/status NoNewPrivs\n")
#define COMMAND_ID(id,name,args,role,stream_role_value,min_args,max_args,summary,detail) CMD_##id,
enum command_id { COMMAND_CATALOG(COMMAND_ID) CMD_UNKNOWN };
#undef COMMAND_ID
#define DOC_FIELD(id,name,args,role,stream_role_value,min_args,max_args,summary,detail) char id[sizeof(args "\0" summary "\0" detail)];
struct command_docs { COMMAND_CATALOG(DOC_FIELD) };
#undef DOC_FIELD
#define DOC_VALUE(id,name,args,role,stream_role_value,min_args,max_args,summary,detail) .id=args "\0" summary "\0" detail,
static const struct command_docs command_docs={ COMMAND_CATALOG(DOC_VALUE) };
#undef DOC_VALUE
struct command_definition { char name[9]; uint8_t role,stream,min_count,max_count; uint16_t doc; };
static_assert(sizeof(struct command_docs)<=UINT16_MAX);
#define COMMAND_CHECK(id,spelling,args,role,stream_role_value,min_args,max_args,summary,detail) static_assert(sizeof(spelling)<=sizeof(((struct command_definition *)0)->name));
COMMAND_CATALOG(COMMAND_CHECK)
#undef COMMAND_CHECK
#define COMMAND_VALUE(id,name,args,role,stream_role_value,min_args,max_args,summary,detail) [CMD_##id]={name,role,stream_role_value,min_args,max_args,(uint16_t)offsetof(struct command_docs,id)},
static const struct command_definition commands[CMD_UNKNOWN]={ COMMAND_CATALOG(COMMAND_VALUE) };
#undef COMMAND_VALUE
#undef COMMAND_CATALOG
static enum command_id find_command(const char *name,size_t length)
{
    for(size_t i=0;i<CMD_UNKNOWN;++i) {
        if(prefix(commands[i].name,name,length) && commands[i].name[length]=='\0') return (enum command_id)i;
    }
    return CMD_UNKNOWN;
}
static enum argument_role command_role(enum command_id id)
{
    return id==CMD_UNKNOWN?ARG_NONE:(enum argument_role)commands[id].role;
}
static bool path_role(enum argument_role role)
{
    return role==ARG_PATH || role==ARG_DIRECTORY;
}
/* Bounded row construction: one n_write transaction instead of separate
 * writes for the prompt, style runs and cursor positioning. */
struct edit_frame { char bytes[COMMAND_LIMIT+128]; size_t used; };
static void frame_bytes(struct edit_frame *frame,const char *text,size_t count)
{
    if(count>sizeof(frame->bytes)-frame->used) output(-N_EIO);
    for(size_t i=0;i<count;++i) frame->bytes[frame->used+i]=text[i];
    frame->used+=count;
}
static void frame_text(struct edit_frame *frame,const char *text)
{
    frame_bytes(frame,text,n_length(text));
}
static void styled_span(struct edit_frame *frame,const char *text,size_t first,size_t last,unsigned role)
{
    if(last<=first) return;
    const size_t count=last-first;
    if(sizeof(frame->bytes)-frame->used<count+64) {
        output(n_write(1,frame->bytes,frame->used)); frame->used=0;
    }
    if(role==1u) frame_text(frame,COLOR_COMMAND);
    else if(role==2u) frame_text(frame,COLOR_DATA);
    else if(role==3u) frame_text(frame,COLOR_OPERATOR);
    else if(role==4u) frame_text(frame,COLOR_WARNING);
    frame_bytes(frame,text+first,count);
    if(role!=0u) frame_text(frame,COLOR_RESET);
}
static void frame_styled(struct edit_frame *frame,const struct edit_line *line,size_t first,size_t last)
{
    char decoded[COMMAND_LIMIT+1];
    size_t at=0,index=0;
    enum argument_role argument=ARG_NONE;
    while(at<last) {
        const struct word_span word=scan_word(line->text,line->length,at,decoded,sizeof(decoded));
        const size_t gap_first=at>first?at:first;
        const size_t gap_last=word.first<last?word.first:last;
        styled_span(frame,line->text,gap_first,gap_last,0);
        if(word.result==WORD_END || word.first>=last) break;
        unsigned role=0;
        if(word.result==WORD_PIPE) { role=3; index=0; argument=ARG_NONE; }
        else {
            if(index==0) {
                role=1;
                if(word.result==WORD_OK) argument=command_role(find_command(decoded,word.length));
            } else if(index==1) role=path_role(argument)?2u:(argument==ARG_TOPIC?1u:0u);
            if(word.result==WORD_OPERATOR || word.result==WORD_BYTE || word.result==WORD_LIMIT) role=4;
            ++index;
        }
        const size_t span_first=word.first>first?word.first:first;
        const size_t span_last=word.last<last?word.last:last;
        styled_span(frame,line->text,span_first,span_last,role);
        if(word.last<=at) { styled_span(frame,line->text,at>first?at:first,last,4); break; }
        at=word.last;
    }
}
/* The table stores a byte offset within command_docs. Each record contains
 * exactly three terminated strings: syntax suffix, summary, detailed help. */
static const char *command_arguments(enum command_id id)
{
    return (const char *)&command_docs+commands[id].doc;
}
static void frame_usage(struct edit_frame *frame,enum command_id id)
{
    frame_text(frame,COLOR_COMMAND); frame_text(frame,commands[id].name); frame_text(frame,COLOR_RESET);
    const char *args=command_arguments(id);
    const bool path=path_role(command_role(id));
    if(path) {
        size_t length=0;
        while(separator(args[length])) ++length;
        while(args[length]!='\0' && !separator(args[length])) ++length;
        frame_text(frame,COLOR_DATA); frame_bytes(frame,args,length); frame_text(frame,COLOR_RESET);
        frame_text(frame,args+length);
    } else frame_text(frame,args);
}
static void command_usage(enum command_id id)
{
    struct edit_frame frame; frame.used=0;
    frame_text(&frame,COLOR_WARNING "Usage: " COLOR_RESET);
    frame_usage(&frame,id); frame_text(&frame,"\n");
    output(n_write(2,frame.bytes,frame.used));
}
static int help(size_t count,char *const args[])
{
    if(count>2) { command_usage(CMD_HELP); return 2; }
    if(count==2) {
        const enum command_id id=find_command(args[1],n_length(args[1]));
        if(id==CMD_UNKNOWN) { usage("Unknown help topic. Use help to list command names.\n"); return 2; }
        const char *syntax=command_arguments(id);
        const char *summary=syntax+n_length(syntax)+1;
        const char *detail=summary+n_length(summary)+1;
        struct edit_frame frame; frame.used=0;
        frame_text(&frame,COLOR_COMMAND "Command: " COLOR_RESET); frame_text(&frame,commands[id].name);
        frame_text(&frame,"\n" COLOR_WARNING "Usage: " COLOR_RESET); frame_usage(&frame,id);
        frame_text(&frame,"\n"); frame_text(&frame,summary); frame_text(&frame,"\n");
        frame_text(&frame,detail);
        output(n_write(1,frame.bytes,frame.used));
        return 0;
    }
    for(size_t i=0;i<CMD_UNKNOWN;++i) {
        const enum command_id id=(enum command_id)i;
        const char *syntax=command_arguments(id);
        const size_t length=n_length(syntax);
        const size_t width=n_length(commands[id].name)+length;
        struct edit_frame frame; frame.used=0;
        frame_usage(&frame,id);
        const size_t padding=width<17?17-width:1;
        for(size_t p=0;p<padding;++p) frame_bytes(&frame," ",1);
        frame_text(&frame,syntax+length+1); frame_text(&frame,"\n");
        output(n_write(1,frame.bytes,frame.used));
    }
    say("Use help COMMAND for arguments and behavior.\nOther names execute from /bin; paths containing / execute directly.\nQuotes group literal text; backslash escapes the next byte outside single quotes.\nPipelines: cat, echo, identity, ls, pwd or version | filter TEXT.\nFurther filter stages allowed; Ctrl-C cancels a foreground pipeline.\nNo expansion. Unquoted < > & ; ` are reserved and rejected.\nEditing: arrows, Home/End, Delete, Ctrl-A/E/W/U/C, Tab completion.\nHistory: up to 16 session commands; no persistent history.\nUse status to inspect the preceding submitted command result.\n");
    return 0;
}
static void render_edit(const struct edit_line *line,size_t columns)
{
    /* The last physical column stays unused to avoid the VT autowrap state. */
    const size_t width=columns-13; /* 10 prompt cells, 2 indicators, 1 unused. */
    const size_t first=line->cursor>=width?line->cursor-width+1:0;
    const size_t visible=line->length-first<width?line->length-first:width;
    struct edit_frame frame; frame.used=0;
    frame_text(&frame,"\r\033[2K" COLOR_COMMAND "nocturne> " COLOR_RESET);
    frame_text(&frame,first!=0?COLOR_WARNING "<" COLOR_RESET:" ");
    frame_styled(&frame,line,first,first+visible);
    if(first+visible<line->length) frame_text(&frame,COLOR_WARNING ">" COLOR_RESET);
    /* CR and cursor-forward establish the exact position without a reply. */
    char digits[20]; size_t pos=sizeof(digits),column=11+line->cursor-first;
    do { digits[--pos]=(char)('0'+(int)(column%10)); column/=10; } while(column!=0);
    frame_text(&frame,"\r\033["); frame_bytes(&frame,digits+pos,sizeof(digits)-pos); frame_text(&frame,"C");
    output(n_write(1,frame.bytes,frame.used));
}
static void submit_edit(const struct edit_line *line)
{
    struct edit_frame frame; frame.used=0;
    frame_text(&frame,"\r\033[2K" COLOR_COMMAND "nocturne> " COLOR_RESET);
    frame_styled(&frame,line,0,line->length);
    frame_text(&frame,"\n"); output(n_write(1,frame.bytes,frame.used));
}
static void remember(const struct edit_line *line)
{
    bool nonempty=false;
    for(size_t i=0;i<line->length;++i) if(!separator(line->text[i])) { nonempty=true; break; }
    if(!nonempty) return;
    if(history_count!=0) {
        const size_t prior=(history_next+HISTORY_LIMIT-1)%HISTORY_LIMIT;
        if(n_equal(history[prior].text,line->text)) return;
    }
    copy_text(history[history_next].text,line->text,line->length);
    history[history_next].length=line->length;
    history_next=(history_next+1)%HISTORY_LIMIT;
    if(history_count<HISTORY_LIMIT) ++history_count;
}
static void history_recall(struct edit_line *line,struct edit_line *draft,size_t *age,bool older)
{
    if(line->rejected) { bell(); return; }
    if(older) {
        if(*age==history_count) { bell(); return; }
        if(*age==0) {
            copy_text(draft->text,line->text,line->length);
            draft->length=line->length; draft->cursor=line->cursor;
        }
        ++*age;
    } else {
        if(*age==0) { bell(); return; }
        --*age;
        if(*age==0) { copy_text(line->text,draft->text,draft->length); line->length=draft->length; line->cursor=draft->cursor; return; }
    }
    const size_t slot=(history_next+HISTORY_LIMIT-*age)%HISTORY_LIMIT;
    copy_text(line->text,history[slot].text,history[slot].length);
    line->length=history[slot].length; line->cursor=line->length;
}
struct completion {
    char common[MAX_NAME+1];
    size_t common_length,count;
    char shown[MATCH_DISPLAY_LIMIT][MAX_NAME+1];
    bool shown_dir[MATCH_DISPLAY_LIMIT],unique_dir;
};
static void completion_add(struct completion *m,const char *name,size_t length,bool directory)
{
    if(m->count==0) {
        copy_text(m->common,name,length); m->common_length=length; m->unique_dir=directory;
    } else {
        size_t i=0;
        while(i<m->common_length && i<length && m->common[i]==name[i]) ++i;
        m->common_length=i; m->common[i]='\0';
    }
    if(m->count<MATCH_DISPLAY_LIMIT) {
        copy_text(m->shown[m->count],name,length); m->shown_dir[m->count]=directory;
    }
    if(m->count<SIZE_MAX) ++m->count;
}
/* The grammar can represent every printable ASCII filename. Control bytes
 * and non-ASCII names remain outside this initial input contract. */
static bool name_eligible(const char *s,size_t count)
{
    for(size_t i=0;i<count;++i) if((unsigned char)s[i]<32 || (unsigned char)s[i]>126) return false;
    return true;
}
/* Canonical literal spelling for a completed decoded word. Do not publish a
 * partial spelling if quoting expansion would exceed the editor capacity. */
static bool escape_word(const char *word,size_t length,char *encoded,size_t capacity,size_t *written)
{
    size_t used=0;
    for(size_t i=0;i<length;++i) {
        const char ch=word[i];
        const bool escape=separator(ch) || ch=='\\' || ch=='\'' || ch=='"' || reserved_operator(ch);
        const size_t need=escape?2u:1u;
        if(need>capacity-used) return false;
        if(escape) encoded[used++]='\\';
        encoded[used++]=ch;
    }
    *written=used;
    return true;
}
static long completion_directory(struct completion *m,const char *directory,const char *part,size_t plen,bool dirs_only)
{
    const long fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(directory),N_O_RDONLY|N_O_DIRECTORY|N_O_CLOEXEC,0);
    if(fd<0) return fd;
    unsigned char records[4096]; long result=0;
    for(;;) {
        const long n=n_call3(N_GETDENTS64,N_ARG(fd),N_ARG(records),sizeof(records));
        if(n==-N_EINTR) continue;
        if(n<0) { result=n; break; }
        if(n==0) break;
        if((unsigned long)n>sizeof(records)) { result=-N_EIO; break; }
        size_t pos=0;
        while(pos<(size_t)n) {
            const size_t remaining=(size_t)n-pos;
            const unsigned char *p=records+pos;
            if(remaining<20) { result=-N_EIO; break; }
            const size_t length=(size_t)p[16]|((size_t)p[17]<<8);
            if(length<20 || length>remaining || length%8!=0) { result=-N_EIO; break; }
            size_t end=19;
            while(end<length && p[end]!=0) ++end;
            if(end==length || end-19>MAX_NAME) { result=-N_EIO; break; }
            const size_t name_length=end-19;
            const char *name=(const char *)(p+19);
            const bool dot_visible=name[0]!='.' || (plen!=0 && part[0]=='.');
            if(name_length!=0 && dot_visible && !n_equal(name,".") && !n_equal(name,"..") &&
               name_eligible(name,name_length) && prefix(name,part,plen)) {
                /* d_type is a hint; resolve symlink and unknown directory targets. */
                bool is_dir=p[18]==4;
                if(p[18]==0 || p[18]==10) {
                    const long child=n_call4(N_OPENAT,N_ARG(fd),N_ARG(name),N_O_RDONLY|N_O_DIRECTORY|N_O_CLOEXEC,0);
                    if(child>=0) {
                        is_dir=true;
                        const long closed=n_call1(N_CLOSE,N_ARG(child));
                        if(closed<0) { result=closed; break; }
                    } else if(child!=-N_ENOTDIR && child!=-N_ENOENT && child!=-N_EACCES && child!=-N_ELOOP && child!=-N_EPERM) { result=child; break; }
                }
                if(!dirs_only || is_dir) completion_add(m,name,name_length,is_dir);
            }
            pos+=length;
        }
        if(result<0) break;
    }
    const long closed=n_call1(N_CLOSE,N_ARG(fd));
    if(closed<0) { if(result<0) report("completion directory read",result); return closed; }
    return result;
}
static void complete(struct edit_line *line)
{
    if(line->rejected) { bell(); return; }
    /* Use the same lexical boundaries as dispatch. A completion may replace
     * only the whole word ending at the cursor, or insert into a word gap. */
    char decoded[COMMAND_LIMIT+1];
    struct word_span word;
    size_t at=0,index=0;
    bool after_pipe=false;
    enum command_id id=CMD_UNKNOWN;
    for(;;) {
        word=scan_word(line->text,line->length,at,decoded,sizeof(decoded));
        if(word.result==WORD_END || line->cursor<word.first) {
            word=(struct word_span){line->cursor,line->cursor,0,WORD_OK};
            decoded[0]='\0'; break;
        }
        if(word.result==WORD_PIPE) {
            if(line->cursor<word.last) { bell(); return; }
            at=word.last; index=0; id=CMD_UNKNOWN; after_pipe=true; continue;
        }
        if(line->cursor<=word.last) {
            if(line->cursor!=word.last || (word.result!=WORD_OK && word.result!=WORD_QUOTE)) { bell(); return; }
            break;
        }
        if(word.result!=WORD_OK) { bell(); return; }
        if(index==0) id=find_command(decoded,word.length);
        ++index; at=word.last;
    }
    const bool first=index==0;
    const enum argument_role argument=first?ARG_NONE:command_role(id);
    if(!first && (index!=1 || (!path_role(argument) && argument!=ARG_TOPIC))) { bell(); return; }
    size_t base=0;
    for(size_t i=0;i<word.length;++i) if(decoded[i]=='/') base=i+1;
    struct completion m={0};
    if(argument==ARG_TOPIC && base!=0) { bell(); return; }
    if(first && after_pipe && base!=0) { bell(); return; }
    const bool command_matches=(first && base==0) || argument==ARG_TOPIC;
    const size_t part_length=word.length-base;
    if(command_matches) {
        for(size_t i=0;i<CMD_UNKNOWN;++i) {
            if(first && after_pipe && commands[i].stream!=STREAM_FILTER) continue;
            const char *name=commands[i].name;
            if(prefix(name,decoded,word.length)) completion_add(&m,name,n_length(name),false);
        }
    } else {
        char directory[COMMAND_LIMIT+1];
        if(base==0) copy_text(directory,".",1); else copy_text(directory,decoded,base);
        const long r=completion_directory(&m,directory,decoded+base,part_length,argument==ARG_DIRECTORY);
        if(r<0) { say("\r\033[2K"); report("completion",r); return; }
    }
    if(m.count==0) { bell(); return; }
    if(m.common_length>part_length || m.count==1) {
        const bool directory=m.count==1 && m.unique_dir;
        if(base>COMMAND_LIMIT-m.common_length || (directory && base+m.common_length==COMMAND_LIMIT)) { bell(); return; }
        copy_text(decoded+base,m.common,m.common_length);
        size_t length=base+m.common_length;
        if(directory) decoded[length++]='/';
        char encoded[COMMAND_LIMIT+1]; size_t count;
        if(!escape_word(decoded,length,encoded,COMMAND_LIMIT,&count)) { bell(); return; }
        /* The separator belongs outside the escaped word. Preserve an
         * already present separator and never overwrite a later token. */
        if(m.count==1 && !directory && word.last==line->length) {
            if(count==COMMAND_LIMIT) { bell(); return; }
            encoded[count++]=' ';
        }
        if(!replace_text(line,word.first,word.last,encoded,count)) bell();
        return;
    }
    say(command_matches?"\r\033[2K" COLOR_COMMAND "Completion matches: " COLOR_RESET:"\r\033[2K" COLOR_DATA "Completion matches: " COLOR_RESET);
    output(n_number(1,(unsigned long)m.count)); say("\n");
    const size_t display=m.count<MATCH_DISPLAY_LIMIT?m.count:MATCH_DISPLAY_LIMIT;
    for(size_t i=0;i<display;++i) {
        char encoded[2*MAX_NAME]; size_t count;
        if(!escape_word(m.shown[i],n_length(m.shown[i]),encoded,sizeof(encoded),&count)) { output(-N_EIO); return; }
        say(command_matches?COLOR_COMMAND:COLOR_DATA); output(n_write(1,encoded,count));
        if(m.shown_dir[i]) say("/");
        say(COLOR_RESET "\n");
    }
    if(m.count>display) say(COLOR_WARNING "Additional matches not displayed; type a longer prefix.\n" COLOR_RESET);
}
/* Character-at-a-time mode is scoped to a shell-owned input transaction. */
static long begin_edit(void)
{
    long r=terminal_ioctl(N_TCGETS,&saved_terminal);
    if(r<0) return r;
    if((saved_terminal.lflag&(N_ICANON|N_ECHO|N_ISIG))!=(N_ICANON|N_ECHO|N_ISIG)) return -N_EINVAL;
    struct n_termios mode=saved_terminal;
    mode.iflag&=~(uint32_t)(N_EDIT_IGNCR|N_EDIT_INLCR|N_EDIT_ISTRIP|N_EDIT_PARMRK|N_EDIT_IXON|N_EDIT_IXOFF);
    mode.iflag|=N_EDIT_ICRNL;
    mode.lflag&=~(uint32_t)(N_ICANON|N_ECHO|N_ISIG|N_EDIT_ECHONL|N_EDIT_IEXTEN);
    mode.cc[N_EDIT_VMIN]=1; mode.cc[N_EDIT_VTIME]=0;
    terminal_active=true;
    r=terminal_ioctl(N_EDIT_TCSETS,&mode);
    if(r<0) return r;
    struct n_termios check;
    r=terminal_ioctl(N_TCGETS,&check);
    if(r<0) return r;
    return same_terminal(&mode,&check)?0:-N_EIO;
}
static int read_command(struct edit_line *line)
{
    clear_edit(line);
    struct edit_line draft={0};
    size_t age=0;
    long r=begin_edit();
    if(r<0) { const long restored=restore_terminal(); if(restored<0) report("restore terminal",restored); report("enter command editor",r); return -1; }
    struct n_edit_winsize size;
    r=terminal_ioctl(N_EDIT_TIOCGWINSZ,&size);
    if(r<0 || size.columns<20) {
        const long restored=restore_terminal(); if(restored<0) report("restore terminal",restored);
        report("terminal dimensions",r<0?r:-N_EINVAL); return -1;
    }
    const size_t columns=size.columns;
    render_edit(line,columns);
    unsigned escape=0,parameter=0,digits=0;
    for(;;) {
        unsigned char c;
        do { r=n_call3(N_READ,0,N_ARG(&c),1); } while(r==-N_EINTR);
        if(r!=1) {
            const long restored=restore_terminal();
            if(restored<0) { report("restore terminal",restored); return -1; }
            if(r==0) { say("\nEnd of input. Powering off.\n"); return 0; }
            report("console read",r<0?r:-N_EIO); return -1;
        }
        if(c==3 || c==21) { clear_edit(line); age=0; escape=0; render_edit(line,columns); continue; }
        if(c=='\n' || c=='\r') {
            if(line->rejected || escape!=0) {
                say("\r\033[2K");
                usage("Command rejected: oversized or incomplete input; re-enter command.\n");
                clear_edit(line); age=0; escape=0; render_edit(line,columns); continue;
            }
            submit_edit(line);
            r=restore_terminal(); if(r<0) { report("restore terminal",r); return -1; }
            remember(line); return 1;
        }
        if(c==27) { escape=1; parameter=0; digits=0; continue; }
        if(escape==1) {
            if(c=='[' || c=='O') { escape=2; continue; }
            escape=0; line->rejected=true; bell(); continue;
        }
        if(escape==2 || escape==3) {
            if(c>='0' && c<='9' && escape==2) {
                if(digits<3) { parameter=parameter*10u+(unsigned)(c-'0'); ++digits; }
                else escape=3;
                continue;
            }
            if(c<0x40 || c>0x7e) { escape=3; continue; }
            if(escape==2 && (digits==0 || (c=='~' && digits!=0))) {
                if(c=='A') history_recall(line,&draft,&age,true);
                else if(c=='B') history_recall(line,&draft,&age,false);
                else if(c=='C') { if(line->cursor<line->length) ++line->cursor; else bell(); }
                else if(c=='D') { if(line->cursor!=0) --line->cursor; else bell(); }
                else if(c=='H' || (c=='~' && (parameter==1 || parameter==7))) line->cursor=0;
                else if(c=='F' || (c=='~' && (parameter==4 || parameter==8))) line->cursor=line->length;
                else if(c=='~' && parameter==3 && line->cursor<line->length) {
                    if(!replace_text(line,line->cursor,line->cursor+1,"",0)) bell();
                    age=0;
                } else bell();
            } else bell();
            escape=0; render_edit(line,columns); continue;
        }
        if(c==4 && line->length==0 && !line->rejected) {
            r=restore_terminal(); if(r<0) { report("restore terminal",r); return -1; }
            say("\nEnd of input. Powering off.\n"); return 0;
        }
        if(c==1) line->cursor=0;
        else if(c==5) line->cursor=line->length;
        else if(c==8 || c==127) {
            if(line->cursor!=0) { if(!replace_text(line,line->cursor-1,line->cursor,"",0)) bell(); age=0; } else bell();
        } else if(c==4) {
            if(line->cursor<line->length) { if(!replace_text(line,line->cursor,line->cursor+1,"",0)) bell();
                    age=0; } else bell();
        } else if(c=='\t') { complete(line); age=0; }
        else if(c==23) {
            size_t first=line->cursor;
            while(first!=0 && separator(line->text[first-1])) --first;
            while(first!=0 && !separator(line->text[first-1])) --first;
            if(!replace_text(line,first,line->cursor,"",0)) bell();
            age=0;
        } else if(c>=32 && c<=126) {
            if(!line->rejected) {
                const char ch=(char)c;
                if(!replace_text(line,line->cursor,line->cursor,&ch,1)) {
                    line->rejected=true; say("\r\033[2K"); usage("Command limit exceeded; Ctrl-U clears rejected input.\n");
                }
            } else bell();
            age=0;
        } else {
            if(c>=128) {
                if(!line->rejected) {
                    line->rejected=true; say("\r\033[2K"); usage("Unsupported command byte; Ctrl-U clears rejected input.\n");
                    render_edit(line,columns);
                } else bell();
            } else bell();
            continue;
        }
        render_edit(line,columns);
    }
}
/* View finite regular text files without executing file-supplied controls.
 * A single bounded logical-record buffer permits exact literal filtering of
 * nonseekable text files; oversized records fail explicitly, not by truncation. */
enum { VIEW_BUFFER=4096 };
static_assert(COMMAND_LIMIT<=UINT16_MAX);
struct view_state {
    struct edit_frame frame;
    size_t width, page_rows, rows_left, column;
    bool styled;
};
static long view_open(const char *path)
{
    /* Pin the resolved object before opening its data. The descriptor link
     * names this pinned object, not a second resolution of the user path. */
    const long pin=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(path),N_VIEW_O_PATH|N_O_CLOEXEC,0);
    if(pin<0) return pin;
    struct n_view_statx info;
    long r=n_call5(N_VIEW_STATX,N_ARG(pin),N_ARG(""),N_VIEW_AT_EMPTY_PATH,N_VIEW_STATX_TYPE,N_ARG(&info));
    if(r==0 && ((info.mask&N_VIEW_STATX_TYPE)==0 || (info.mode&N_VIEW_S_IFMT)!=N_VIEW_S_IFREG)) r=-N_EINVAL;
    long fd=-N_EIO;
    if(r==0) {
        static const char stem[]="/proc/self/fd/";
        char name[sizeof(stem)+20], digits[20];
        size_t at=sizeof(digits);
        unsigned long value=(unsigned long)pin;
        do { digits[--at]=(char)('0'+(int)(value%10)); value/=10; } while(value!=0);
        for(size_t i=0;i<sizeof(stem)-1;++i) name[i]=stem[i];
        copy_text(name+sizeof(stem)-1,digits+at,sizeof(digits)-at);
        fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(name),N_O_RDONLY|N_VIEW_O_NONBLOCK|N_O_CLOEXEC,0);
        if(fd<0) r=fd;
    } else if(r>0) r=-N_EIO;
    const long closed=n_call1(N_CLOSE,N_ARG(pin));
    if(closed<0) {
        if(r<0) report("view open/type check",r);
        if(fd>=0) {
            const long release=n_call1(N_CLOSE,N_ARG(fd));
            if(release<0) report("view data close",release);
        }
        return closed;
    }
    return r<0?r:fd;
}
static long view_dimensions(struct view_state *state)
{
    struct n_edit_winsize size;
    const long r=terminal_ioctl(N_EDIT_TIOCGWINSZ,&size);
    if(r<0) return r;
    if(size.columns<24 || size.rows<3) return -N_EINVAL;
    state->width=(size_t)size.columns-1;
    state->page_rows=(size_t)size.rows-1;
    return 0;
}
static void view_flush(struct view_state *state)
{
    if(state->frame.used!=0) {
        output(n_write(1,state->frame.bytes,state->frame.used));
        state->frame.used=0;
    }
}
static void view_bytes(struct view_state *state,const char *bytes,size_t count)
{
    if(count>sizeof(state->frame.bytes)-state->frame.used) view_flush(state);
    frame_bytes(&state->frame,bytes,count);
}
static void view_style(struct view_state *state,bool styled)
{
    if(styled==state->styled) return;
    if(styled) view_bytes(state,COLOR_DATA,sizeof(COLOR_DATA)-1);
    else view_bytes(state,COLOR_RESET,sizeof(COLOR_RESET)-1);
    state->styled=styled;
}
/* Return 1 to continue, 0 for cancellation, or a negative kernel error.
 * No background polling: the readiness check is made only before a file read. */
static long view_cancel_pending(void)
{
    struct n_view_pollfd input={0,N_VIEW_POLLIN,0};
    long r;
    do { r=n_call3(N_VIEW_POLL,N_ARG(&input),1,0); } while(r==-N_EINTR);
    if(r<0) return r;
    if(r==0) return 1;
    if(r!=1 || (input.revents&(N_VIEW_POLLERR|N_VIEW_POLLHUP|N_VIEW_POLLNVAL))!=0 || (input.revents&N_VIEW_POLLIN)==0) return -N_EIO;
    unsigned char keys[64];
    do { r=n_call3(N_READ,0,N_ARG(keys),sizeof(keys)); } while(r==-N_EINTR);
    if(r<=0) return r;
    if((unsigned long)r>sizeof(keys)) return -N_EIO;
    for(size_t i=0;i<(size_t)r;++i) if(keys[i]=='q' || keys[i]=='Q' || keys[i]==3 || keys[i]==4) return 0;
    return 1;
}
static long view_pause(struct view_state *state)
{
    view_style(state,false); view_flush(state);
    say(COLOR_WARNING "[view] Space/Enter/q" COLOR_RESET);
    for(;;) {
        unsigned char key;
        long r;
        do { r=n_call3(N_READ,0,N_ARG(&key),1); } while(r==-N_EINTR);
        if(r!=1) { say("\r\033[2K"); return r<=0?r:-N_EIO; }
        if(key=='q' || key=='Q' || key==3 || key==4) { say("\r\033[2K"); return 0; }
        if(key==' ' || key=='\n' || key=='\r') {
            say("\r\033[2K");
            r=view_dimensions(state);
            if(r<0) return r;
            state->rows_left=key==' '?state->page_rows:1;
            return 1;
        }
        bell();
    }
}
static long view_row(struct view_state *state)
{
    if(state->rows_left==0) {
        const long r=view_pause(state);
        if(r!=1) return r;
    }
    view_style(state,false);
    view_bytes(state,"\n",1);
    --state->rows_left;
    state->column=0;
    return 1;
}
static long view_atom(struct view_state *state,const char *bytes,size_t count,bool styled)
{
    /* Atoms are one printable byte or an escaped byte of four cells. */
    if(count>state->width-state->column) {
        const long r=view_row(state);
        if(r!=1) return r;
    }
    if(state->rows_left==0) {
        const long r=view_pause(state);
        if(r!=1) return r;
    }
    view_style(state,styled);
    view_bytes(state,bytes,count);
    state->column+=count;
    return 1;
}
static long view_number(struct view_state *state,size_t number)
{
    char digits[20]; size_t at=sizeof(digits);
    do { digits[--at]=(char)('0'+(int)(number%10)); number/=10; } while(number!=0);
    while(at<sizeof(digits)) {
        const long r=view_atom(state,digits+at,1,true);
        if(r!=1) return r;
        ++at;
    }
    return view_atom(state,": ",2,true);
}
static void view_pattern(const char *text,size_t length,uint16_t failure[COMMAND_LIMIT])
{
    if(length==0) return;
    failure[0]=0;
    size_t matched=0;
    for(size_t i=1;i<length;++i) {
        while(matched!=0 && text[i]!=text[matched]) matched=failure[matched-1];
        if(text[i]==text[matched]) ++matched;
        failure[i]=(uint16_t)matched;
    }
}
static size_t view_find(const unsigned char *line,size_t length,const char *text,size_t text_length,const uint16_t failure[COMMAND_LIMIT])
{
    size_t matched=0;
    for(size_t i=0;i<length;++i) {
        while(matched!=0 && line[i]!=(unsigned char)text[matched]) matched=failure[matched-1];
        if(line[i]==(unsigned char)text[matched]) ++matched;
        if(matched==text_length) return i+1-matched;
    }
    return SIZE_MAX;
}
static long view_line(struct view_state *state,const unsigned char *line,size_t length,size_t number,const char *text,size_t text_length,const uint16_t failure[COMMAND_LIMIT],size_t *matches)
{
    size_t match=SIZE_MAX;
    if(text_length!=0) {
        match=view_find(line,length,text,text_length,failure);
        if(match==SIZE_MAX) return 1;
        ++*matches; /* At most one matching-line count per counted line. */
        const long r=view_number(state,number);
        if(r!=1) return r;
    }
    static const char hex[]="0123456789abcdef";
    for(size_t i=0;i<length;++i) {
        const unsigned char c=line[i];
        const bool styled=match!=SIZE_MAX && i>=match && i-match<text_length;
        long r;
        if(c=='\t') {
            if(state->column==state->width) {
                r=view_row(state);
                if(r!=1) return r;
            }
            /* Tabs expand in the displayed coordinate space. */
            const size_t spaces=8-state->column%8;
            for(size_t j=0;j<spaces;++j) {
                r=view_atom(state," ",1,styled);
                if(r!=1) return r;
            }
        } else if(c>=32 && c<=126 && c!='\\') {
            const char ch=(char)c;
            r=view_atom(state,&ch,1,styled);
            if(r!=1) return r;
        } else {
            const char escaped[4]={'\\','x',hex[c>>4],hex[c&15]};
            r=view_atom(state,escaped,sizeof(escaped),styled);
            if(r!=1) return r;
        }
    }
    return view_row(state);
}
static int view_file(const char *path,const char *text)
{
    const size_t text_length=text==NULL?0:n_length(text);
    if(text!=NULL && text_length==0) { command_usage(CMD_VIEW); return 2; }
    if(text_length>COMMAND_LIMIT) { report("view search length",-N_ERANGE); return 1; }
    const long fd=view_open(path);
    if(fd<0) { report("view open regular text file",fd); return 1; }
    struct view_state state={0};
    long result=view_dimensions(&state);
    if(result==0) result=begin_edit();
    const bool entered=result==0;
    size_t lines=0,matches=0,used=0;
    bool oversized=false;
    if(entered) {
        state.rows_left=state.page_rows;
        uint16_t failure[COMMAND_LIMIT];
        view_pattern(text,text_length,failure);
        unsigned char input[VIEW_BUFFER],line[VIEW_BUFFER];
        result=1;
        while(result==1) {
            result=view_cancel_pending();
            if(result!=1) break;
            long n;
            do { n=n_call3(N_READ,N_ARG(fd),N_ARG(input),sizeof(input)); } while(n==-N_EINTR);
            if(n<0) { result=n; break; }
            if((unsigned long)n>sizeof(input)) { result=-N_EIO; break; }
            if(n==0) {
                if(used!=0) {
                    if(lines==SIZE_MAX) { result=-N_ERANGE; break; }
                    ++lines;
                    result=view_line(&state,line,used,lines,text,text_length,failure,&matches);
                }
                break;
            }
            for(size_t i=0;i<(size_t)n;++i) {
                if(input[i]=='\n') {
                    if(lines==SIZE_MAX) { result=-N_ERANGE; break; }
                    ++lines;
                    result=view_line(&state,line,used,lines,text,text_length,failure,&matches);
                    used=0;
                    if(result!=1) break;
                } else {
                    if(used==sizeof(line)) { oversized=true; result=-N_ERANGE; break; }
                    line[used++]=input[i];
                }
            }
        }
    }
    view_style(&state,false); view_flush(&state);
    const long closed=n_call1(N_CLOSE,N_ARG(fd));
    long flushed=0;
    if(terminal_active) {
        /* All input received during this viewer belongs to its control session.
         * Discard unconsumed keys before returning to command interpretation. */
        do { flushed=n_call3(N_IOCTL,0,N_VIEW_TCFLSH,N_VIEW_TCIFLUSH); } while(flushed==-N_EINTR);
    }
    const long restored=restore_terminal();
    if(closed<0) report("view close",closed);
    if(flushed<0) report("view discard control input",flushed);
    if(restored<0) report("view restore terminal",restored);
    if(restored<0 || flushed<0) n_exit(126);
    if(!entered) { report("view terminal setup",result); return 1; }
    if(result<0) { report(oversized?"view record exceeds 4096 bytes; stopped without truncating it":"view read or presentation",result); return 1; }
    if(closed<0) return 1;
    if(result==0) { say(COLOR_WARNING "[view] Cancelled.\n" COLOR_RESET); return 130; }
    say(COLOR_DATA "[view] " COLOR_RESET);
    if(text_length!=0) {
        output(n_number(1,(unsigned long)matches)); say(" matching lines of ");
    }
    output(n_number(1,(unsigned long)lines)); say(" lines read.\n");
    return 0;
}
static void signal_mode(bool ignore)
{
    long result=n_signal(N_SIGINT,ignore);
    if(result==0) result=n_signal(N_SIGQUIT,ignore);
    if(result==0) result=n_signal(N_SIGTSTP,true); /* No background jobs in this command contract. */
    if(result<0) { report("configure command signals",result); n_exit(126); }
}
/* Display the live command-session identity without spawning a process. */
static int identity(void)
{
    const long pid=n_call0(N_GETPID);
    if(pid<0) { report("identity process",pid); return 1; }
    const long uid=n_call0(N_GETUID);
    if(uid<0) { report("identity user",uid); return 1; }
    const long euid=n_call0(N_GETEUID);
    if(euid<0) { report("identity effective user",euid); return 1; }
    const long gid=n_call0(N_GETGID);
    if(gid<0) { report("identity group",gid); return 1; }
    const long egid=n_call0(N_GETEGID);
    if(egid<0) { report("identity effective group",egid); return 1; }
    const long groups=n_call2(N_GETGROUPS,0,0);
    if(groups<0) { report("identity supplementary groups",groups); return 1; }
    const long no_new_privs=n_call5(N_PRCTL,N_PR_GET_NO_NEW_PRIVS,0,0,0,0);
    if(no_new_privs<0) { report("identity privilege acquisition",no_new_privs); return 1; }
    if(no_new_privs>1) { report("identity privilege result",-N_EIO); return 1; }
    say("Process: "); output(n_number(1,(unsigned long)pid)); say("\n");
    say("User: "); output(n_number(1,(unsigned long)uid));
    say("  Effective: "); output(n_number(1,(unsigned long)euid)); say("\n");
    say("Group: "); output(n_number(1,(unsigned long)gid));
    say("  Effective: "); output(n_number(1,(unsigned long)egid)); say("\n");
    say("Supplementary groups: "); output(n_number(1,(unsigned long)groups)); say("\n");
    say(no_new_privs==1?"NoNewPrivs: enabled\n":"NoNewPrivs: disabled\n");
    return 0;
}
static int pwd(void)
{
    char path[PATH_CAPACITY];
    const long n=n_call2(N_GETCWD,N_ARG(path),sizeof(path));
    if(n<0) { report("pwd",n); return 1; }
    if(n==0 || (unsigned long)n>sizeof(path) || path[n-1]!='\0') { report("pwd result",-N_EIO); return 1; }
    output(n_write(1,path,(size_t)n-1)); say("\n");
    return 0;
}
static int list_directory(const char *path)
{
    const long fd=n_call4(N_OPENAT,N_ARG(N_AT_FDCWD),N_ARG(path),N_O_RDONLY|N_O_DIRECTORY|N_O_CLOEXEC,0);
    if(fd<0) { report("ls",fd); return 1; }
    unsigned char records[4096];
    int result=0;
    for(;;) {
        const long n=n_call3(N_GETDENTS64,N_ARG(fd),N_ARG(records),sizeof(records));
        if(n==-N_EINTR) continue;
        if(n<0) { report("ls directory read",n); result=1; break; }
        if(n==0) break;
        if((unsigned long)n>sizeof(records)) { report("ls record size",-N_EIO); result=1; break; }
        size_t pos=0; bool valid=true;
        while(pos<(size_t)n) {
            const size_t remaining=(size_t)n-pos;
            const unsigned char *p=records+pos;
            if(remaining<20) { valid=false; break; }
            const size_t length=(size_t)p[16]|((size_t)p[17]<<8);
            if(length<20 || length>remaining || length%8!=0) { valid=false; break; }
            size_t name=19;
            while(name<length && p[name]!=0) ++name;
            if(name==length) { valid=false; break; }
            if(!((name==20 && p[19]=='.') || (name==21 && p[19]=='.' && p[20]=='.'))) {
                static const char hex[]="0123456789abcdef";
                char escaped[4*255+1]; size_t count=0;
                if(name-19>255) { valid=false; break; }
                for(size_t i=19;i<name;++i) {
                    const unsigned char c=p[i];
                    if(c>=32 && c<=126 && c!='\\') escaped[count++]=(char)c;
                    else { escaped[count++]='\\'; escaped[count++]='x'; escaped[count++]=hex[c>>4]; escaped[count++]=hex[c&15]; }
                }
                escaped[count++]='\n'; output(n_write(1,escaped,count));
            }
            pos+=length;
        }
        if(!valid) { report("ls malformed directory record",-N_EIO); result=1; break; }
    }
    const long closed=n_call1(N_CLOSE,N_ARG(fd));
    if(closed<0) { report("ls close",closed); result=1; }
    return result;
}
[[noreturn]] static void exec_command(char *const argv[])
{
    char path[COMMAND_LIMIT+6];
    const char *program=argv[0];
    bool has_slash=false;
    size_t length=0;
    for(;program[length]!='\0';++length) if(program[length]=='/') has_slash=true;
    if(!has_slash) {
        if(length>COMMAND_LIMIT) { report("command path",-N_EINVAL); n_exit(126); }
        path[0]='/'; path[1]='b'; path[2]='i'; path[3]='n'; path[4]='/';
        for(size_t i=0;i<=length;++i) path[5+i]=program[i];
        program=path;
    }
    char *const environment[]={NULL};
    const long result=n_call3(N_EXECVE,N_ARG(program),N_ARG(argv),N_ARG(environment));
    report("execute command",result); n_exit(126);
}
static int execute(char *const argv[])
{
    const long child=n_call0(N_FORK);
    if(child<0) { report("create command process",child); return 126; }
    if(child==0) { signal_mode(false); exec_command(argv); }
    int status;
    const long result=n_wait(child,&status);
    if(result!=child) { report("wait for command",result<0?result:-N_EIO); n_exit(126); }
    const int termination=status&127;
    if(termination!=0) {
        say(COLOR_WARNING "Command signal: "); output(n_number(1,(unsigned long)termination)); say(COLOR_RESET "\n");
        return 128+termination;
    }
    const int code=(status>>8)&255;
    if(code!=0) { say(COLOR_ERROR "Command exit: "); output(n_number(1,(unsigned long)code)); say(COLOR_RESET "\n"); }
    return code;
}
/* These data-producing built-ins share their ordinary command behavior with
 * pipeline children. They never modify the owning shell or terminal. */
static int source_command(enum command_id id,size_t count,char *const args[])
{
    if(count<commands[id].min_count || count>commands[id].max_count) { command_usage(id); return 2; }
    switch(id) {
    case CMD_IDENTITY: return identity();
    case CMD_PWD: return pwd();
    case CMD_LS: return list_directory(count==2?args[1]:".");
    case CMD_ECHO:
        for(size_t i=1;i<count;++i) { if(i!=1) say(" "); say(args[i]); }
        say("\n"); return 0;
    default: report("pipeline source contract",-N_EINVAL); return 2;
    }
}
/* A bounded plan owns only decoded words, their null-delimited argv spans,
 * and stage identities. No operation starts until the entire plan is valid. */
struct command_stage { size_t first,count; enum command_id id; };
struct command_plan {
    char *args[2*ARGUMENT_LIMIT+1];
    struct command_stage stages[ARGUMENT_LIMIT];
    size_t count;
};
struct pipeline_result { size_t count; int codes[ARGUMENT_LIMIT]; };
static int parse_command(const struct edit_line *line,char *decoded,struct command_plan *plan)
{
    size_t at=0,used=0,words=0,slots=0,first=0;
    plan->count=0;
    for(;;) {
        const struct word_span word=scan_word(line->text,line->length,at,decoded+used,COMMAND_LIMIT+1-used);
        if(word.result==WORD_END || word.result==WORD_PIPE) {
            if(slots==first) {
                if(word.result==WORD_END && plan->count==0) return 0;
                usage("Command rejected: empty pipeline stage.\n"); return 2;
            }
            if(plan->args[first][0]=='\0') { usage("Command rejected: empty executable name.\n"); return 2; }
            if(plan->count==ARGUMENT_LIMIT) { usage("Command rejected: too many stages.\n"); return 2; }
            const enum command_id id=find_command(plan->args[first],n_length(plan->args[first]));
            plan->stages[plan->count++]=(struct command_stage){first,slots-first,id};
            plan->args[slots++]=NULL;
            if(word.result==WORD_END) break;
            first=slots; at=word.last; continue;
        }
        if(word.result!=WORD_OK) {
            const char *message="Command rejected: invalid or oversized argument.\n";
            if(word.result==WORD_QUOTE) message="Command rejected: unclosed quote.\n";
            else if(word.result==WORD_ESCAPE) message="Command rejected: incomplete escape.\n";
            else if(word.result==WORD_OPERATOR) message="Command rejected: unsupported unquoted operator. Quote or escape literal text.\n";
            usage(message); return 2;
        }
        if(words==ARGUMENT_LIMIT) { usage("Command rejected: too many arguments.\n"); return 2; }
        ++words;
        plan->args[slots++]=decoded+used;
        used+=word.length+1; at=word.last;
    }
    if(plan->count==1) return 0;
    for(size_t i=0;i<plan->count;++i) {
        const struct command_stage *stage=&plan->stages[i];
        if(stage->id==CMD_UNKNOWN || commands[stage->id].stream!=(i==0?STREAM_SOURCE:STREAM_FILTER)) {
            usage("Pipeline rejected: use a documented source first and filter stages afterward.\n"); return 2;
        }
        if(stage->count<commands[stage->id].min_count || stage->count>commands[stage->id].max_count ||
           (stage->id==CMD_FILTER && plan->args[stage->first+1][0]=='\0')) {
            command_usage(stage->id); return 2;
        }
    }
    return 0;
}
/* All intermediate filter output is literal data, not console presentation.
 * A final console filter escapes unsafe bytes and highlights the first match. */
static void filter_emit(const unsigned char *line,size_t length,size_t match,size_t text_length,bool newline,bool to_console)
{
    if(!to_console) {
        output(n_write(1,(const char *)line,length));
        if(newline) say("\n");
        return;
    }
    struct edit_frame frame; frame.used=0;
    static const char hex[]="0123456789abcdef";
    for(size_t i=0;i<length;++i) {
        /* Space for an escaped byte, two color runs and a final newline. */
        if(sizeof(frame.bytes)-frame.used<32) {
            output(n_write(1,frame.bytes,frame.used)); frame.used=0;
        }
        if(i==match) frame_text(&frame,COLOR_DATA);
        if(i==match+text_length) frame_text(&frame,COLOR_RESET);
        const unsigned char c=line[i];
        if((c>=32 && c<=126 && c!='\\') || c=='\t') {
            const char ch=(char)c; frame_bytes(&frame,&ch,1);
        } else {
            const char escaped[4]={'\\','x',hex[c>>4],hex[c&15u]};
            frame_bytes(&frame,escaped,sizeof(escaped));
        }
    }
    frame_text(&frame,COLOR_RESET "\n");
    output(n_write(1,frame.bytes,frame.used));
}
static int filter_stream(const char *text,bool to_console)
{
    const size_t text_length=n_length(text);
    if(text_length==0 || text_length>COMMAND_LIMIT) { command_usage(CMD_FILTER); return 2; }
    uint16_t failure[COMMAND_LIMIT]; view_pattern(text,text_length,failure);
    unsigned char buffer[VIEW_BUFFER],line[VIEW_BUFFER]; size_t length=0;
    for(;;) {
        const long n=n_call3(N_READ,0,N_ARG(buffer),sizeof(buffer));
        if(n==-N_EINTR) continue;
        if(n<0) { report("filter read",n); return 1; }
        if(n==0) break;
        if((unsigned long)n>sizeof(buffer)) { report("filter read size",-N_EIO); return 1; }
        for(size_t i=0;i<(size_t)n;++i) {
            if(buffer[i]=='\n') {
                const size_t match=view_find(line,length,text,text_length,failure);
                if(match!=SIZE_MAX) filter_emit(line,length,match,text_length,true,to_console);
                length=0;
            } else {
                if(length==sizeof(line)) { usage("Filter stopped: logical line exceeds 4096 bytes.\n"); return 1; }
                line[length++]=buffer[i];
            }
        }
    }
    if(length!=0) {
        const size_t match=view_find(line,length,text,text_length,failure);
        if(match!=SIZE_MAX) filter_emit(line,length,match,text_length,false,to_console);
    }
    return 0;
}
/* Pipeline ownership: one rolling data pipe plus a launch gate and readiness
 * channel. The parent holds the gate until every stage has set its descriptors,
 * process group, signal dispositions and mask. No stage consumes data early. EOF on the gate is a denial, never permission. */
static bool pipe_close(int *fd)
{
    if(*fd<0) return true;
    const long r=n_call1(N_CLOSE,N_ARG(*fd));
    *fd=-1; /* The native close contract releases the descriptor even on EINTR. */
    if(r<0) { report("pipeline close",r); return false; }
    return true;
}
static bool pipe_create(int pair[2])
{
    const long r=n_call2(N_PIPE_PIPE2,N_ARG(pair),N_O_CLOEXEC);
    if(r<0) { report("pipeline pipe2",r); return false; }
    if(r!=0 || pair[0]<3 || pair[1]<3 || pair[0]==pair[1]) {
        report("pipeline descriptor identity",-N_EIO); return false;
    }
    return true;
}
static void stage_check(long result,const char *operation)
{
    if(result<0) { report(operation,result); n_exit(126); }
}
[[noreturn]] static void run_stage(const struct command_plan *plan,size_t i,int incoming,int next[2],int gate[2],int ready[2],long group,uint64_t mask)
{
    stage_check(n_call2(N_PIPE_SETPGID,0,N_ARG(group)),"pipeline child group");
    signal_mode(false);
    stage_check(n_signal(N_PIPE_SIGPIPE,false),"pipeline SIGPIPE disposition");
    if(incoming>=0) stage_check(n_call3(N_DUP3,N_ARG(incoming),0,0),"pipeline input binding");
    if(next[1]>=0) stage_check(n_call3(N_DUP3,N_ARG(next[1]),1,0),"pipeline output binding");
    bool closed=pipe_close(&incoming);
    if(!pipe_close(&next[0])) closed=false;
    if(!pipe_close(&next[1])) closed=false;
    if(!pipe_close(&gate[1])) closed=false;
    if(!pipe_close(&ready[0])) closed=false;
    if(!closed) n_exit(126);
    stage_check(n_write((unsigned)ready[1],"R",1),"pipeline readiness notification");
    if(!pipe_close(&ready[1])) n_exit(126);
    char token;
    long result;
    do { result=n_call3(N_READ,N_ARG(gate[0]),N_ARG(&token),1); } while(result==-N_EINTR);
    if(result!=1 || token!='G') { if(result<0) report("pipeline launch gate",result); n_exit(126); }
    if(!pipe_close(&gate[0])) n_exit(126);
    stage_check(n_call4(N_PIPE_SIGPROCMASK,N_PIPE_SIG_SETMASK,N_ARG(&mask),0,sizeof(mask)),"pipeline child signal mask");
    const struct command_stage *stage=&plan->stages[i];
    char *const *args=plan->args+stage->first;
    if(stage->id==CMD_FILTER) n_exit(filter_stream(args[1],i+1==plan->count));
    if(stage->id==CMD_CAT || stage->id==CMD_VERSION) exec_command(args);
    n_exit(source_command(stage->id,stage->count,args));
}
static int termination_code(int raw)
{
    const int signal=raw&127;
    return signal!=0?128+signal:(raw>>8)&255;
}
/* Each PID remains owned until a terminal wait record is collected. On a
 * launch or wait failure the still-owned stages are killed and reaped before
 * the shell can return. Unstarted or unobserved stages are never called passes. */
static bool abort_stages(long children[ARGUMENT_LIMIT],struct pipeline_result *result)
{
    bool ok=true;
    bool killed[ARGUMENT_LIMIT]={0};
    for(size_t i=0;i<result->count;++i) if(children[i]>0) {
        const long r=n_call2(N_PIPE_KILL,N_ARG(children[i]),N_PIPE_SIGKILL);
        if(r<0) { report("pipeline terminate stage",r); ok=false; }
        else killed[i]=true;
    }
    for(size_t i=0;i<result->count;++i) if(children[i]>0) {
        int raw=0;
        long r;
        do { r=n_call4(N_WAIT4,N_ARG(children[i]),N_ARG(&raw),killed[i]?0u:N_PIPE_WNOHANG,0); } while(r==-N_EINTR);
        if(r!=children[i]) { report("pipeline reap stage",r<0?r:-N_EIO); ok=false; }
        else { result->codes[i]=termination_code(raw); children[i]=0; }
    }
    return ok;
}
static int run_pipeline(const struct command_plan *plan,struct pipeline_result *result)
{
    result->count=plan->count;
    for(size_t i=0;i<result->count;++i) result->codes[i]=-1;
    long children[ARGUMENT_LIMIT]={0};
    int gate[2]={-1,-1},ready[2]={-1,-1},next[2]={-1,-1},incoming=-1;
    const long shell_group=n_call0(N_PIPE_GETPGRP);
    int foreground=0;
    long r=terminal_ioctl(N_PIPE_TIOCGPGRP,&foreground);
    if(r<0 || shell_group<=0 || shell_group>INT32_MAX || foreground!=(int)shell_group) {
        report("pipeline foreground ownership",r<0?r:-N_EIO); return 126;
    }
    const uint64_t block=UINT64_C(1)<<(N_PIPE_SIGTTOU-1);
    uint64_t saved_mask=0;
    r=n_call4(N_PIPE_SIGPROCMASK,N_PIPE_SIG_BLOCK,N_ARG(&block),N_ARG(&saved_mask),sizeof(saved_mask));
    if(r<0) { report("pipeline foreground signal mask",r); return 126; }
    const uint64_t required_unblocked=(UINT64_C(1)<<(N_SIGINT-1))|(UINT64_C(1)<<(N_SIGQUIT-1))|(UINT64_C(1)<<(N_PIPE_SIGPIPE-1));
    bool ok=(saved_mask&required_unblocked)==0;
    if(!ok) report("pipeline inherited signal mask",-N_EINVAL);
    struct n_sigaction saved_pipe;
    bool pipe_disposition_changed=false;
    if(ok) {
        r=n_call4(N_SIGACTION,N_PIPE_SIGPIPE,0,N_ARG(&saved_pipe),sizeof(saved_pipe.mask));
        if(r==0) r=n_signal(N_PIPE_SIGPIPE,true);
        if(r<0) { report("pipeline launch signal disposition",r); ok=false; }
        else pipe_disposition_changed=true;
    }
    long group=0;
    bool foreground_changed=false;
    if(ok) ok=pipe_create(gate) && pipe_create(ready);
    for(size_t i=0;ok && i<plan->count;++i) {
        if(i+1<plan->count && !pipe_create(next)) { ok=false; break; }
        const long child=n_call0(N_FORK);
        if(child<0) { report("pipeline fork",child); ok=false; break; }
        if(child==0) run_stage(plan,i,incoming,next,gate,ready,group,saved_mask);
        children[i]=child; result->codes[i]=-2;
        if(group==0) group=child;
        r=n_call2(N_PIPE_SETPGID,N_ARG(child),N_ARG(group));
        if(r<0) { report("pipeline parent group",r); ok=false; break; }
        if(!pipe_close(&incoming)) ok=false;
        if(!pipe_close(&next[1])) ok=false;
        incoming=next[0]; next[0]=-1;
    }
    if(ok) {
        if(!pipe_close(&gate[0])) ok=false;
        if(!pipe_close(&ready[1])) ok=false;
    }
    if(ok) {
        size_t acknowledged=0;
        char acknowledgements[ARGUMENT_LIMIT];
        for(;;) {
            do { r=n_call3(N_READ,N_ARG(ready[0]),N_ARG(acknowledgements),sizeof(acknowledgements)); } while(r==-N_EINTR);
            if(r<0) { report("pipeline readiness read",r); ok=false; break; }
            if(r==0) break;
            if((unsigned long)r>sizeof(acknowledgements) || (size_t)r>plan->count-acknowledged) { ok=false; break; }
            for(size_t i=0;i<(size_t)r;++i) if(acknowledgements[i]!='R') ok=false;
            acknowledged+=(size_t)r;
            if(!ok) break;
        }
        if(acknowledged!=plan->count || !ok) { report("pipeline incomplete readiness",-N_EIO); ok=false; }
        if(!pipe_close(&ready[0])) ok=false;
    }
    if(ok) {
        if(group<=0 || group>INT32_MAX) { report("pipeline group identity",-N_EIO); ok=false; }
        else {
            int selected=(int)group;
            /* A successful or uncertain handoff requires restoration. */
            foreground_changed=true;
            r=terminal_ioctl(N_PIPE_TIOCSPGRP,&selected);
            if(r==0) r=terminal_ioctl(N_PIPE_TIOCGPGRP,&foreground);
            if(r<0 || foreground!=selected) { report("pipeline foreground handoff",r<0?r:-N_EIO); ok=false; }
        }
    }
    if(ok) {
        char permits[ARGUMENT_LIMIT];
        for(size_t i=0;i<plan->count;++i) permits[i]='G';
        r=n_write((unsigned)gate[1],permits,plan->count);
        if(r<0) { report("pipeline launch permission",r); ok=false; }
        if(!pipe_close(&gate[1])) ok=false;
    }
    if(ok) {
        size_t remaining=plan->count;
        while(remaining!=0) {
            int raw=0;
            do { r=n_call4(N_WAIT4,N_ARG(-group),N_ARG(&raw),N_PIPE_WUNTRACED,0); } while(r==-N_EINTR);
            size_t i=0;
            while(i<plan->count && (children[i]!=r || children[i]<=0)) ++i;
            if(r<=0 || i==plan->count) { report("pipeline wait ownership",r<0?r:-N_EIO); ok=false; break; }
            if((raw&255)==127) { usage("Pipeline stopped unexpectedly; terminating owned stages.\n"); ok=false; break; }
            result->codes[i]=termination_code(raw); children[i]=0; --remaining;
        }
    }
    /* Closing an unreleased gate denies execution. On any failure, close
     * parent endpoints, then terminate and reap the still-owned stages. */
    if(!pipe_close(&incoming)) ok=false;
    if(!pipe_close(&next[0])) ok=false;
    if(!pipe_close(&next[1])) ok=false;
    if(!pipe_close(&ready[0])) ok=false;
    if(!pipe_close(&ready[1])) ok=false;
    if(!pipe_close(&gate[0])) ok=false;
    if(!pipe_close(&gate[1])) ok=false;
    const bool ownership=ok || abort_stages(children,result);
    bool restored=true;
    if(foreground_changed) {
        int selected=(int)shell_group;
        r=terminal_ioctl(N_PIPE_TIOCSPGRP,&selected);
        if(r==0) r=terminal_ioctl(N_PIPE_TIOCGPGRP,&foreground);
        if(r<0 || foreground!=selected) { report("pipeline restore foreground",r<0?r:-N_EIO); restored=false; }
    }
    if(pipe_disposition_changed) {
        r=n_call4(N_SIGACTION,N_PIPE_SIGPIPE,N_ARG(&saved_pipe),0,sizeof(saved_pipe.mask));
        if(r<0) { report("pipeline restore SIGPIPE disposition",r); restored=false; }
    }
    r=n_call4(N_PIPE_SIGPROCMASK,N_PIPE_SIG_SETMASK,N_ARG(&saved_mask),0,sizeof(saved_mask));
    if(r<0) { report("pipeline restore signal mask",r); restored=false; }
    if(!ownership || !restored) n_exit(126);
    if(!ok) return 126;
    int aggregate=0;
    /* Rightmost nonzero status; no failed producer is masked by a successful filter. */
    for(size_t i=0;i<result->count;++i) if(result->codes[i]!=0) aggregate=result->codes[i];
    if(aggregate!=0) { say(COLOR_ERROR "Pipeline exit: "); output(n_number(1,(unsigned long)aggregate)); say(COLOR_RESET " (use status for stages)\n"); }
    return aggregate;
}
static void show_status(int code,const struct pipeline_result *pipeline)
{
    say(code==0?COLOR_SUCCESS "Status: ":COLOR_ERROR "Status: ");
    output(n_number(1,(unsigned long)code));
    say(code==0?" (success)" COLOR_RESET "\n":" (nonzero)" COLOR_RESET "\n");
    for(size_t i=0;i<pipeline->count;++i) {
        say(COLOR_COMMAND "Stage " COLOR_RESET); output(n_number(1,(unsigned long)(i+1))); say(": ");
        const int stage=pipeline->codes[i];
        if(stage==-1) say(COLOR_WARNING "not started" COLOR_RESET "\n");
        else if(stage<0) say(COLOR_ERROR "unobserved" COLOR_RESET "\n");
        else {
            say(stage==0?COLOR_SUCCESS:COLOR_ERROR); output(n_number(1,(unsigned long)stage));
            say(stage==0?" (success)" COLOR_RESET "\n":" (nonzero)" COLOR_RESET "\n");
        }
    }
}
int n_main(int argc,char *const argv0[])
{
    (void)argc; (void)argv0;
    if(n_call0(N_GETEUID)<=0 || n_call0(N_GETEGID)<=0) { usage("nsh: privileged session refused\n"); return 126; }
    signal_mode(true);
    say("\n\033[2J\033[H\033[36mNOCTURNE\033[0m\nInitial native command environment\nRAM root; unprivileged session; no persistent volumes mounted.\nType help or help COMMAND; Tab completes names; Up/Down recalls history.\n\n");
    struct edit_line editor;
    int last_status=0;
    struct pipeline_result last_pipeline={0};
    for(;;) {
        const int input=read_command(&editor);
        if(input<0) return 126;
        if(input==0) return N_SESSION_POWEROFF;
        char decoded[COMMAND_LIMIT+1];
        struct command_plan plan;
        const int parsed=parse_command(&editor,decoded,&plan);
        if(parsed!=0) { last_pipeline.count=0; last_status=parsed; continue; }
        if(plan.count==0) continue;
        if(plan.count>1) { last_status=run_pipeline(&plan,&last_pipeline); continue; }
        const enum command_id id=plan.stages[0].id;
        const size_t count=plan.stages[0].count;
        char *const *args=plan.args;
        if(id!=CMD_STATUS || count!=1) last_pipeline.count=0;
        switch(id) {
        case CMD_HELP: last_status=help(count,args); break;
        case CMD_IDENTITY: case CMD_PWD: case CMD_LS: case CMD_ECHO:
            last_status=source_command(id,count,args); break;
        case CMD_FILTER:
            usage("filter requires a preceding pipeline source. Use help filter.\n"); last_status=2; break;
        case CMD_CD:
            if(count!=2) { command_usage(id); last_status=2; break; }
            {
                const long r=n_call1(N_CHDIR,N_ARG(args[1]));
                if(r<0) { report("cd",r); last_status=1; } else last_status=0;
            }
            break;
        case CMD_VIEW:
            if(count==2 || count==3) last_status=view_file(args[1],count==3?args[2]:NULL); else { command_usage(id); last_status=2; }
            break;
        case CMD_CLEAR:
            if(count==1) { say("\033[2J\033[H"); last_status=0; } else { command_usage(id); last_status=2; }
            break;
        case CMD_STATUS:
            if(count!=1) { command_usage(id); last_status=2; break; }
            show_status(last_status,&last_pipeline);
            break;
        case CMD_POWEROFF: case CMD_EXIT: case CMD_REBOOT:
            if(count!=1) { command_usage(id); last_status=2; break; }
            return id==CMD_REBOOT?N_SESSION_REBOOT:N_SESSION_POWEROFF;
        case CMD_CAT: case CMD_VERSION: case CMD_UNKNOWN:
            last_status=execute(args); break;
        }
    }
}
