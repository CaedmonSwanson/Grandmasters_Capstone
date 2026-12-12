// UCI is just lines of text through pipes to another executable.
// Reads are nonblocking: the raylib loop never waits for the opponent.
#define _POSIX_C_SOURCE 200809L
#include "uci.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

double fight_now(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

void uci_init(UciEngine *engine){
    *engine = (UciEngine){.input = -1, .output = -1};
}

static bool fail(UciEngine *engine, const char *message){
    snprintf(engine->error, sizeof(engine->error), "%s", message);
    engine->status = UCI_ERROR;
    return false;
}

void uci_close(UciEngine *engine){
    if(engine->pid > 0){
        kill(-engine->pid, SIGKILL); // Its own process group, not the UI's.
        while(waitpid(engine->pid, NULL, 0) < 0 && errno == EINTR){}
    }
    if(engine->input >= 0) close(engine->input);
    if(engine->output >= 0) close(engine->output);
    uci_init(engine);
}

static bool send_text(UciEngine *engine, const char *text){
    size_t remaining = strlen(text);
    while(remaining > 0){
        ssize_t sent = write(engine->input, text, remaining);
        if(sent < 0 && errno == EINTR) continue;
        if(sent <= 0) return fail(engine, "Could not write to opponent pipe");
        text += sent;
        remaining -= (size_t)sent;
    }
    return true;
}

bool uci_start(UciEngine *engine, const char *path, int elo,
               const char *error_log){
    uci_close(engine);
    signal(SIGPIPE, SIG_IGN); // A crashed opponent cannot kill the UI.
    int input[2] = {-1,-1}, output[2] = {-1,-1};
    if(pipe(input) != 0 || pipe(output) != 0){
        for(int i = 0; i < 2; i++){
            if(input[i] >= 0) close(input[i]);
            if(output[i] >= 0) close(output[i]);
        }
        return fail(engine, "Could not create opponent pipes");
    }
    // Other local search workers must not inherit these pipe endpoints.
    for(int i = 0; i < 2; i++){
        fcntl(input[i], F_SETFD, FD_CLOEXEC);
        fcntl(output[i], F_SETFD, FD_CLOEXEC);
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, input[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, output[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, error_log,
                                    O_WRONLY|O_CREAT|O_APPEND, 0644);
    posix_spawn_file_actions_addclose(&actions, input[1]);
    posix_spawn_file_actions_addclose(&actions, output[0]);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attributes, 0);
    char *args[] = {(char *)path, NULL};
    int error = posix_spawn(&engine->pid, path, &actions, &attributes, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    close(input[0]);
    close(output[1]);
    if(error != 0){
        close(input[1]); close(output[0]); engine->pid = 0;
        return fail(engine, strerror(error));
    }
    engine->input = input[1]; engine->output = output[0];
    fcntl(engine->input, F_SETFL, O_NONBLOCK);
    fcntl(engine->output, F_SETFL, O_NONBLOCK);
    engine->elo = elo;
    engine->status = UCI_STARTING;
    /* The laptop allows 5 s. A cold start has to read the whole executable
     * (Stockfish 17 embeds its 75 MiB network) from storage first: measured
     * 6.7 s from the Pi 5's SD card against 0.5 s once it is cached. */
    engine->deadline = fight_now() + 30;
    return send_text(engine, "uci\n");
}

static void handle_line(UciEngine *engine, const char *line){
    if(strncmp(line, "id name ", 8) == 0){
        snprintf(engine->name, sizeof(engine->name), "%s", line+8);
    }
    if(strncmp(line, "option name UCI_Elo ", sizeof("option name UCI_Elo ")-1) == 0){
        engine->has_elo = true;
        const char *minimum = strstr(line, " min ");
        const char *maximum = strstr(line, " max ");
        if(minimum) engine->elo_min = atoi(minimum+5);
        if(maximum) engine->elo_max = atoi(maximum+5);
    }
    if(strncmp(line, "option name Use NNUE ", 21) == 0) engine->has_nnue = true;
    if(strncmp(line, "option name UCI_LimitStrength ", sizeof("option name UCI_LimitStrength ")-1) == 0) engine->has_limit = true;
    if(strcmp(line, "uciok") == 0 && engine->status == UCI_STARTING){
        if(engine->elo > 0 && (!engine->has_elo || !engine->has_limit)){
            fail(engine, "Opponent does not expose UCI strength options");
            return;
        }
        if(engine->elo > 0 && (engine->elo < engine->elo_min || engine->elo > engine->elo_max)){
            fail(engine, "Requested Elo is outside this engine's advertised range");
            return;
        }
        char settings[512];
        snprintf(settings, sizeof(settings),
                 "setoption name Threads value 1\n"
                 "setoption name Hash value 16\n"
                 "setoption name Ponder value false\n");
        if(!send_text(engine, settings)) return;
        if(engine->has_nnue && !send_text(engine, "setoption name Use NNUE value false\n")) return;
        if(engine->elo > 0){
            snprintf(settings, sizeof(settings),
                     "setoption name UCI_LimitStrength value true\n"
                     "setoption name UCI_Elo value %d\n", engine->elo);
            if(!send_text(engine, settings)) return;
        }
        else if(!send_text(engine, "setoption name UCI_LimitStrength value false\n")) return;
        engine->status = UCI_SETTING;
        send_text(engine, "ucinewgame\nisready\n");
    }
    else if(strcmp(line, "readyok") == 0 && engine->status == UCI_SETTING){
        engine->status = UCI_READY;
    }
    else if(strncmp(line, "bestmove ", 9) == 0 && engine->status == UCI_THINKING){
        if(sscanf(line+9, "%7s", engine->bestmove) != 1){
            fail(engine, "Malformed bestmove response");
        }
        else engine->status = UCI_MOVED;
    }
    else if(strncmp(line, "info ", 5) == 0 && engine->status == UCI_THINKING){
        // Secondary MultiPV lines are not the principal evaluation.
        const char *multi = strstr(line, " multipv ");
        bool principal = !multi || atoi(multi+9) == 1;
        const char *value = strstr(line, " nodes ");
        if(value) engine->nodes = strtoull(value+7, NULL, 10);
        value = strstr(line, " time ");
        if(value) engine->search_seconds = strtod(value+6, NULL)/1000.0;
        value = strstr(line, " depth ");
        if(value && principal) engine->depth = atoi(value+7);
        value = strstr(line, " score cp ");
        if(value && principal){ engine->score = atoi(value+10); engine->has_score = true; }
        value = strstr(line, " score mate ");
        if(value && principal){
            int distance = atoi(value+12);
            engine->score = distance >= 0 ? 32000-distance : -32000-distance;
            engine->has_score = true;
        }
        // Scores reported by UCI are relative to the searching side.
        if(principal && (strstr(line, " score cp ") || strstr(line, " score mate ")) &&
           engine->search_black) engine->score = -engine->score;
    }
}

UciStatus uci_poll(UciEngine *engine){
    if(engine->status == UCI_OFF || engine->status == UCI_ERROR) return engine->status;
    // Bound the work per frame even if an engine prints huge amounts of info.
    for(int chunk = 0; chunk < 16; chunk++){
        size_t space = sizeof(engine->buffer)-1-engine->used;
        if(space == 0){ fail(engine, "Opponent output line too long"); break; }
        ssize_t bytes = read(engine->output, engine->buffer+engine->used, space);
        if(bytes < 0 && errno == EINTR) continue;
        if(bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if(bytes <= 0){
            if(engine->status != UCI_MOVED) fail(engine, "Opponent exited or pipe failed");
            break;
        }
        engine->used += (size_t)bytes;
        engine->buffer[engine->used] = '\0';
        char *newline;
        while((newline = memchr(engine->buffer, '\n', engine->used)) != NULL){
            size_t length = (size_t)(newline-engine->buffer);
            *newline = '\0';
            if(length > 0 && engine->buffer[length-1] == '\r') engine->buffer[length-1] = '\0';
            handle_line(engine, engine->buffer);
            size_t consumed = length+1;
            engine->used -= consumed;
            memmove(engine->buffer, engine->buffer+consumed, engine->used);
        }
    }
    if(engine->pid > 0){
        int result;
        if(waitpid(engine->pid, &result, WNOHANG) == engine->pid){
            engine->pid = 0;
            if(engine->status != UCI_MOVED) fail(engine, "Opponent process ended");
        }
    }
    if((engine->status == UCI_STARTING || engine->status == UCI_SETTING ||
        engine->status == UCI_THINKING) && fight_now() > engine->deadline){
        fail(engine, "Opponent handshake/search timeout");
    }
    return engine->status;
}

bool uci_search(UciEngine *engine, const char *moves, int milliseconds){
    if(engine->status != UCI_READY && engine->status != UCI_MOVED) return false;
    char command[4096];
    int size = snprintf(command, sizeof(command),
                        "position startpos moves %s\ngo movetime %d\n", moves, milliseconds);
    if(size < 0 || (size_t)size >= sizeof(command)) return fail(engine, "Position command too long");
    engine->bestmove[0] = '\0';
    engine->nodes = 0;
    engine->depth = engine->score = 0;
    engine->has_score = false;
    engine->search_seconds = 0;
    int count = 0;
    for(const char *p = moves; *p; p++) if(*p != ' ' && (p == moves || p[-1] == ' ')) count++;
    engine->search_black = (count%2) != 0;
    engine->started = fight_now();
    /* 30 s of slack, as for the handshake: right after a boot the SD card is busy (the
     * show reads ~260 MB of RFID field data while Stockfish pages in its 75 MiB network)
     * and a first reply took longer than 5 s, which ended the game for no reason. */
    engine->deadline = engine->started + milliseconds/1000.0 + 30;
    engine->status = UCI_THINKING;
    return send_text(engine, command);
}
