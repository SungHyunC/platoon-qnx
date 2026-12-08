# Codelab: failing safe on QNX 8.0

Two things a control program on QNX 8.0 needs when something around it fails, each
built and tried on a QNX 8.0 target in one C file:

- **Part 1, a dead-man actuator.** A resource manager that one process drives, and
  that puts its device into a safe state the moment that process dies.
- **Part 2, a wait that stays bounded.** How long a `MsgSend` with a `TimerTimeout`
  can really wait when the server gets no CPU, and a way to bound the wait anyway.

Both come from the truck platoon in this repository (`qnx/world/world.c`,
`qnx/truck/truck.c`), but you need nothing else from it.

# Part 1: a dead-man actuator

You will build [`codelab/deadman.c`](../codelab/deadman.c) and try it on the target.

## What you will build

A resource manager that puts two files into the path space:

| Path | Mode | What |
|---|---|---|
| `/dev/codelab/actuator` | `0200`, owned by one user | write a number as text (`0.5`): the actuator's command |
| `/dev/codelab/state` | `0444` | read it: the command, who set it, the counters, the last events |

with three rules:

1. Only the owner may open the actuator, and only for writing.
2. The first connection that writes drives the actuator. Writes on any other
   connection fail with `EBUSY`, root's too.
3. When the driving connection goes away (its process closed it, exited, crashed or
   was killed), the command becomes the safe value 0 at once. When that process is
   alive but has not written for longer than a watchdog time, the same happens.

## What you will learn

- The parts of a resource manager: the dispatch layer, the default `iofunc_*`
  handlers, and your own `io_read`, `io_write` and `io_close_ocb`.
- How the mode and owner of a path you attach decide who may open it.
- The open control block (OCB): one per open, and how to tell one connection from
  another.
- Why a resource manager learns at once that a client process has ended, and how to
  use that.
- A periodic timer that sends pulses into the same single-threaded loop, so that no
  locks are needed.
- Why a copy of the writer's descriptor in another process keeps its connection open,
  and how `O_CLOEXEC` prevents that.

## What you need

- QNX SDP 8.0 on your development host, with your own licence (myQNX account), and
  its environment in your shell: `source ~/qnx800/qnxsdp-env.sh` (use the path where
  you installed it).
- A QNX 8.0 target that you can log in to, where you can run commands as root. The
  outputs below were captured on the SDP's Quick Start Target Image for QEMU (x86_64;
  QNX Software Center package `com.qnx.qnx800.quickstart.qemu`), whose user `qnxuser`
  may use `sudo`. On another target, use its login user and its way of becoming root.
- [`codelab/deadman.c`](../codelab/deadman.c) from this repository.

## 1. The idea

A process that drives a machine can end at any moment: a bug, a crash, a kill by an
operator or by the system. The machine must not go on doing what it was last told.
The classic answer is a dead-man switch: the machine acts only while its driver is
there, and falls back to a safe state when it is not.

On QNX, a device is served by a *resource manager*: an ordinary process that takes
over a path name. When a client opens the path, the resource manager creates an
*open control block* (OCB) for that open, and every `write()` on that file
descriptor arrives with the same OCB. When the client closes the descriptor, the
resource manager's close handler runs for that OCB. A client that ends without
closing (it exited, crashed or was killed) has its descriptors closed for it, and
the same handler runs.

So the resource manager knows which connection drives the actuator (its OCB), and it
learns when that connection is gone, without polling and without any help from the
client. A watchdog covers the remaining case: a client that is still there but has
stopped sending.

## 2. The code, part by part

The program has a single thread. Every open, write, read and close, and every timer
tick, is handled one after another in that thread, so the state needs no locks:

```c
#define SAFE_CMD 0.0 /* what the actuator gets when nobody drives it (think: brake) */

static iofunc_attr_t attr_act, attr_state;
static iofunc_ocb_t *writer; /* the connection that drives the actuator, or NULL */
static pid_t writer_pid;
static double cmd = SAFE_CMD;
static const char *source = "nobody yet (safe state)";
```

### 2.1 The dispatch layer and the handlers

```c
    if ((dpp = dispatch_create()) == NULL) {
        perror("dispatch_create");
        return EXIT_FAILURE;
    }
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &iof);
    iof.read = io_read;
    iof.write = io_write;
    iof.close_ocb = io_close_ocb;
```

`dispatch_create()` creates the channel that clients' messages arrive on.
`iofunc_func_init()` fills two tables with the library's default handlers: the
*connect* functions (open and the like, which work on path names) and the *I/O*
functions (read, write, stat, close and so on, which work on an open file). Three
I/O handlers are replaced with our own. The default open handler stays: it checks
permissions and creates the OCB.

### 2.2 The paths, and who may open them

```c
    iofunc_attr_init(&attr_act, S_IFNAM | 0200, NULL, NULL);
    attr_act.uid = owner;
    iofunc_attr_init(&attr_state, S_IFNAM | 0444, NULL, NULL);
    if (resmgr_attach(dpp, &rattr, "/dev/codelab/actuator", _FTYPE_ANY, 0, &cf, &iof,
                      &attr_act) == -1 ||
        resmgr_attach(dpp, &rattr, "/dev/codelab/state", _FTYPE_ANY, 0, &cf, &iof,
                      &attr_state) == -1) {
```

Each path has an *attribute structure*, much like an inode: its type, mode, owner and
group. The default open handler compares the client's user and group with it, as a
file system would. Mode `0200` with the owner given by `-u` means that only that user
may open the actuator, and only for writing; nobody may open it for reading. The
state file may be read by anyone and written by nobody.

Root gets past these checks, as with ordinary files. That is why rule 2, one writer,
is a separate check in `io_write`.

`resmgr_attach()` needs the ability to add names to the path space
(`PROCMGR_AID_PATHSPACE`), which root has: start the program as root. A real driver
would give up root once its paths are attached (see "Going further").

### 2.3 `io_write`: one writer

```c
    /* the default checks: opened for writing? */
    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (ocb->attr != &attr_act) return EBADF;
    if (writer != NULL && writer != ocb) {
        /* another connection drives the actuator: one writer only, whoever asks */
        refused++;
        event("write from pid %d refused: EBUSY", ctp->info.pid);
        return EBUSY;
    }
    nbytes = (size_t)_IO_WRITE_GET_NBYTES(msg);
    if (nbytes == 0 || nbytes >= sizeof(text)) return EINVAL;
    if (resmgr_msgread(ctp, text, nbytes, sizeof(msg->i)) != (ssize_t)nbytes) return EIO;
    text[nbytes] = '\0';
    v = strtod(text, &end);
    if (end == text || !isfinite(v)) return EINVAL;
    if (writer == NULL) {
        writer = ocb;
        writer_pid = ctp->info.pid;
        event("pid %d is the writer", writer_pid);
    }
```

The OCB pointer is what tells connections apart: every open has its own. The first
OCB that writes a valid command becomes `writer`; a write on any other OCB is refused
with `EBUSY`, whoever its process belongs to. `ctp->info.pid` is the pid of the
process that sent the message. `resmgr_msgread()` copies the written bytes out of the
client's message, after its header (`msg->i`). The handler then tells the client how
many bytes were written and returns:

```c
    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    return _RESMGR_NPARTS(0);
```

Returning an `errno` value instead (`EBUSY`, `EINVAL`) makes the client's `write()`
fail with that error.

### 2.4 `io_close_ocb`: the dead-man

```c
static int io_close_ocb(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *ocb)
{
    if (ocb == writer) {
        /* The writer's connection is gone: it closed the file, exited, crashed or was
         * killed (the kernel closes the connections of a process that dies, and the
         * resource manager gets this call). Nobody drives the actuator: safe state, now,
         * without waiting for the watchdog. */
        writer = NULL;
        cmd = SAFE_CMD;
        source = "dead-man: the writer's connection closed";
        event("writer pid %d gone: safe state", writer_pid);
        writer_pid = 0;
    }
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}
```

This is the whole dead-man. The library calls `close_ocb` when the last descriptor
that refers to an open is closed, by the client or for it. After the safe state is
set, the default handler frees the OCB. The next connection that writes becomes the
new writer: a restarted driver takes over without any extra step.

### 2.5 The watchdog: a pulse timer in the same loop

```c
    if ((code = pulse_attach(dpp, MSG_FLAG_ALLOC_PULSE, 0, watchdog, NULL)) == -1 ||
        (coid = message_connect(dpp, MSG_FLAG_SIDE_CHANNEL)) == -1) {
        perror("pulse_attach / message_connect");
        return EXIT_FAILURE;
    }
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1) {
```

`pulse_attach()` reserves a pulse code on the dispatch channel and names the function
to call when a pulse with that code arrives. `message_connect()` opens a connection to
our own channel (a side channel, so it is not one of the process's file
descriptors). The timer then sends that pulse on that connection every 50 ms
(`timer_settime()` with a 50 ms interval). The loop receives the pulse like any
message and calls `watchdog()`, in the same thread as `io_write()`:

```c
    if (writer != NULL && !silent && now_ns() - last_write_ns > watchdog_ns) {
        /* the writer is alive (its connection is open) but has stopped commanding */
        silent = 1;
        cmd = SAFE_CMD;
        source = "dead-man: the writer is silent (watchdog)";
```

A silent writer stays the writer: other connections are still refused, and its next
write takes effect again. The check runs every 50 ms, so the safe state comes between
the watchdog time and 50 ms after it.

### 2.6 `io_read`: the state file

```c
    if (ocb->offset == 0) {
        /* a new read from the start: a fresh snapshot */
        len = (size_t)snprintf(text, sizeof(text),
                               "command %.2f, set by %s\n"
                               "writer pid %d, writes %u, refused %u\n"
                               "last events:\n",
                               cmd, source, (int)writer_pid, writes, refused);
        /* ... then the last events, one per line ... */
    }
    len = strlen(text);
    off = (size_t)ocb->offset;
    n = off >= len ? 0 : len - off;
    if (n > (size_t)_IO_READ_GET_NBYTES(msg)) n = (size_t)_IO_READ_GET_NBYTES(msg);
    ocb->offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, n);
    if (n == 0) return _RESMGR_NPARTS(0); /* end of file */
    return _RESMGR_PTR(ctp, text + off, n);
```

Every open has its own offset, in its OCB. A read from offset 0 takes a fresh
snapshot; the next reads continue in it, and a read past its end returns 0 bytes,
which `cat` takes as the end of the file. `_RESMGR_PTR()` replies with the bytes
straight from our buffer. The event times are seconds since the target booted
(`CLOCK_MONOTONIC`).

### 2.7 The loop

```c
    ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            perror("dispatch_block");
            return EXIT_FAILURE;
        }
        dispatch_handler(ctp);
    }
```

`dispatch_block()` waits for the next message or pulse; `dispatch_handler()` calls
the handler for it: an I/O function of the resource manager, or `watchdog()`.

## 3. Build it and copy it to the target

On your development host:

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o deadman codelab/deadman.c -lm
scp deadman qnxuser@TARGET:/tmp/
```

`-Vgcc_ntox86_64` builds for an x86_64 target such as the QEMU image. For an AArch64
board use `-Vgcc_ntoaarch64le` (not tried for this codelab). `-lm` is for
`isfinite()`.

## 4. Run it and try it

Everything below runs on the target as the login user, in `/tmp`. The lines that
start with `$` are the commands; what follows each is its output, copied from a run
on the QNX 8.0 quick start image under QEMU. We ran them with the target's `sh`, which
on this image is a Korn shell (`/bin/sh`); in `bash`, the login shell, the shell's own
error messages read differently.

### 4.1 Start it

Start the resource manager as root, with your own user (its number, from `id`) as the
actuator's owner and a watchdog of 500 ms, and look at what it put into the path
space:

```
$ id
uid=1000(qnxuser) gid=1000(qnxuser) groups=1000(qnxuser),27(sudo),2001(abuild),36(screen),521(sensor)
$ sudo /tmp/deadman -u 1000 -w 500 &
deadman: /dev/codelab/actuator (owner uid 1000, mode 0200), /dev/codelab/state; watchdog 500 ms
$ ls -l /dev/codelab
total 0
n-w-------  1 qnxuser root 0 2026-12-08 18:52 actuator
nr--r--r--  1 root    root 0 2026-12-08 18:52 state
$ cat /dev/codelab/state
command 0.00, set by nobody yet (safe state)
writer pid 0, writes 0, refused 0
last events:
```

The `n` in front of each mode is the type given to `iofunc_attr_init()`, `S_IFNAM`: a
name in the path space, not a file on a disk. The actuator belongs to `qnxuser`, who
alone may write it; anyone may read the state file. Nobody has written a command yet,
so the command is the safe value.

### 4.2 Drive the actuator

A writer that sends 0.4 every 0.2 s. `exec 3>` opens the actuator once, as
descriptor 3, and the loop writes on that one connection. `3>&-` starts each
`sleep` without descriptor 3 (why, in 4.7). Start it in the background and read the
state a second later:

```
$ sh -c 'exec 3>/dev/codelab/actuator; while echo 0.4 >&3; do sleep 0.2 3>&-; done' &
$ cat /dev/codelab/state
command 0.40, set by the writer
writer pid 182587421, writes 5, refused 0
last events:
     14703.444 s  pid 182587421 is the writer
```

The `echo` is built into the shell, so the writer is the `sh` that runs the loop: its
first write made its connection the writer.

### 4.3 Somebody else tries

A second connection of the same user, then root:

```
$ /bin/echo 1.0 > /dev/codelab/actuator
echo: write: Resource busy
$ sudo sh -c '/bin/echo 1.0 > /dev/codelab/actuator'
echo: write: Resource busy
```

Both could open the actuator: the user owns it, and root gets past the permission
checks. Both writes failed with `EBUSY` (`Resource busy`): another connection drives
the actuator. We use `/bin/echo` here, not the shell's built-in `echo`, because the
built-in `echo` of this `sh` does not report a failed write: the refusal would go
unseen.

### 4.4 Kill the writer

Kill the writer, with the pid that the state file shows:

```
$ kill -9 182587421; sleep 0.1; cat /dev/codelab/state
command 0.00, set by dead-man: the writer's connection closed
writer pid 0, writes 6, refused 2
last events:
     14703.444 s  pid 182587421 is the writer
     14704.469 s  write from pid 182661152 refused: EBUSY
     14704.523 s  write from pid 182693922 refused: EBUSY
     14704.536 s  writer pid 182587421 gone: safe state
```

`kill -9` sends `SIGKILL`, which a process cannot catch: the writer closed nothing
itself. Its connection was closed for it, `io_close_ocb()` ran for its OCB, and the
command went to 0. The kill came after root's refused write at 14704.523 s, so the
safe state followed it within 13 ms. The events also show the two refused writes of
4.3.

The dead-man acts when the last descriptor of the writer's open is closed. Here that
was the writer's own descriptor 3; 4.7 shows a case where it is not.

### 4.5 A writer that hangs

This writer opens the actuator, sends one command and then waits for a `sleep` with
the connection open: alive, but silent. (`3>&-` again keeps the descriptor out of the
`sleep`, so the shell alone holds the connection.)

```
$ sh -c 'exec 3>/dev/codelab/actuator; echo 0.7 >&3; sleep 30 3>&-' &
$ sleep 1; cat /dev/codelab/state
command 0.00, set by dead-man: the writer is silent (watchdog)
writer pid 182747165, writes 7, refused 2
last events:
     14703.444 s  pid 182587421 is the writer
     14704.469 s  write from pid 182661152 refused: EBUSY
     14704.523 s  write from pid 182693922 refused: EBUSY
     14704.536 s  writer pid 182587421 gone: safe state
     14704.656 s  pid 182747165 is the writer
     14705.167 s  writer pid 182747165 silent for 500 ms: safe state
$ /bin/echo 1.0 > /dev/codelab/actuator
echo: write: Resource busy
$ kill -9 182747165; sleep 0.1; cat /dev/codelab/state
command 0.00, set by dead-man: the writer's connection closed
writer pid 0, writes 7, refused 3
last events:
     14704.523 s  write from pid 182693922 refused: EBUSY
     14704.536 s  writer pid 182587421 gone: safe state
     14704.656 s  pid 182747165 is the writer
     14705.167 s  writer pid 182747165 silent for 500 ms: safe state
     14705.683 s  write from pid 182792223 refused: EBUSY
     14705.690 s  writer pid 182747165 gone: safe state
```

The new process became the writer with its first write: nobody drove the actuator.
511 ms after that write, the watchdog set the safe state. The silent process is still
the writer, so another connection's write is refused. When it is killed, its connection
closes as in 4.4.

### 4.6 Another owner

Stop the resource manager, and start it again with another user as the owner:

```
$ sudo slay deadman
$ sudo /tmp/deadman -u 4242 &
deadman: /dev/codelab/actuator (owner uid 4242, mode 0200), /dev/codelab/state; watchdog 500 ms
$ ls -l /dev/codelab/actuator
n-w-------  1 4242 root 0 2026-12-08 18:52 /dev/codelab/actuator
$ /bin/echo 1.0 > /dev/codelab/actuator
sh: cannot create /dev/codelab/actuator: Permission denied
$ sudo slay deadman
```

`ls` shows the number because this target has no user 4242. Now the open itself
fails: we are not the owner, and the mode gives nothing to anyone else. The error
comes from the shell, which could not open the file for `>`; `/bin/echo` never ran.

### 4.7 A copy of the writer's descriptor

A process passes its descriptors on to the programs it starts, unless they are marked
close-on-exec, and a copy refers to the same open: the same OCB. The library calls
`io_close_ocb()` only when the last of them is closed. So while a child holds a copy,
the writer's connection stays open, even after the writer has died.

To see it, start the resource manager with a watchdog of 10 s, so that only the
dead-man acts, and let the writer start a `sleep` with a copy of its descriptor
(`4>&3`: descriptor 3 again, as descriptor 4). Kill the writer a second later:

```
$ sudo /tmp/deadman -u 1000 -w 10000 &
deadman: /dev/codelab/actuator (owner uid 1000, mode 0200), /dev/codelab/state; watchdog 10000 ms
$ sh -c 'exec 3>/dev/codelab/actuator; echo 0.6 >&3; sleep 3 4>&3 & wait' &
$ kill -9 183029789; sleep 0.3; cat /dev/codelab/state
command 0.60, set by the writer
writer pid 183029789, writes 1, refused 0
last events:
     14735.824 s  pid 183029789 is the writer
$ cat /dev/codelab/state
command 0.00, set by dead-man: the writer's connection closed
writer pid 0, writes 1, refused 0
last events:
     14735.824 s  pid 183029789 is the writer
     14738.829 s  writer pid 183029789 gone: safe state
$ sudo slay deadman
```

The writer was dead, and the command stayed at 0.60: the `sleep` still held the open.
The safe state came when the `sleep` ended, 3 s after the write.

Why `4>&3`, and not descriptor 3 itself? This `sh` does not pass on the descriptors
above 2 that `exec` opens, so its children never get descriptor 3; a redirection on a
command, such as `4>&3`, it does pass on. Other shells, `bash` among them, pass on
both. Had such a shell run the loop of 4.2, every `sleep` would have got a copy of
descriptor 3 but for `3>&-`, and a killed writer would have brought the safe state
only when its `sleep` ended. A driver should not depend on its shell: if it starts
other programs, it opens its actuator close-on-exec:

```c
fd = open("/dev/codelab/actuator", O_WRONLY | O_CLOEXEC);
```

## Going further

- **Give up root.** Once its paths are attached, the program no longer needs root.
  The platoon's processes keep only the abilities they still need and then change to
  their own user (`qnx/common/qutil.c`: `drop_privileges`, with `procmgr_ability()`,
  `setgroups()`, `setgid()`, `setuid()`).
- **Restart the driver.** The System Launch and Monitor (`slm`) can start the driver
  again when it dies; with the dead-man above, the new process simply becomes the
  next writer. The platoon does this for every truck (`qnx/slm/platoon-slm.xml`).
- **More threads.** With a thread pool, handlers run at the same time and the state
  needs a lock (for example `iofunc_attr_lock()` on the attribute structure).
- **Per-open data.** To keep data with each open (say, a snapshot per reader), extend
  the OCB with your own structure; the QNX guide *Writing a Resource Manager*
  describes how.
- **Binary commands.** Text is easy to try from a shell. A real actuator would take a
  fixed binary structure with a sequence number, as the platoon's `accel_cmd_t` does.

## The same pattern in the platoon

In the platoon, the world process (`qnx/world/world.c`) owns one actuator per truck,
`/dev/platoon/<i>/accel`, with mode `0200` and the truck's own user as owner, one
writer per actuator (`io_write`), the dead-man in `io_close_ocb`, and a watchdog. The
experiment P5 kills a truck's process in the middle of a hard braking; what the world
did, and how soon, is in [RESULTS.md](RESULTS.md).

# Part 2: a wait that stays bounded

You will build [`qnx/tools/replytimeout.c`](../qnx/tools/replytimeout.c) and run it on
the target. We wrote it after experiment P4 found a wait in the platoon that did not
stay within its bound. It reproduces that wait with nothing else running, and it also
contains the fix.

## What you will build

One program, one process, and these threads:

| Thread | Scheduling | What it does |
|---|---|---|
| server | `SCHED_FIFO` 12 | receives on a channel created with `_NTO_CHF_FIXED_PRIORITY` and answers each request after 20 µs of work |
| client | `SCHED_FIFO` 55 | sends a request every 10 ms; each may take at most 2 ms |
| load | `SCHED_FIFO` 15, `-n` threads | spin from 1 s to 4 s after the start |
| probe | `SCHED_FIFO` 30, with `-p` | in the middle of the load, reads the state of every thread of the process |
| helper | `SCHED_FIFO` 55, with `-c` | the fix: makes the client's calls for it (section 5) |

The client stands for a control loop, and the server for a service that the loop may
ask but must not wait for: in the platoon, a truck's controller and the learned
predictor. The load stands for anything that runs between the two priorities. The
program prints every request that took more than twice its bound, a summary, and with
`-p` what the probe saw.

## What you will learn

- How `TimerTimeout()` bounds a blocking kernel call such as `MsgSend()`, and what the
  channel flags `_NTO_CHF_FIXED_PRIORITY` and `_NTO_CHF_UNBLOCK` change.
- Why a bound on a wait has to be tried against a server that gets no CPU at all, not
  only against a slow one.
- How a thread reads the state of every thread of its own process from procfs
  (`devctl()` with `DCMD_PROC_TIDSTATUS`).
- A wait whose bound does not depend on the server: a helper thread, and a condition
  variable with a `CLOCK_MONOTONIC` deadline.

## What you need

- The SDP and the target of Part 1.
- The number of CPUs of the target, because the load has to take all of them.
  `pidin info` lists one `Processor` line per CPU:

  ```
  $ pidin info
  CPU:X86_64 Release:8.0.0  FreeMem:3847MB/4095MB BootTime:Dec 08 14:47:44 UTC 2026
  Processes: 3, Threads: 3
  Processor1: 10880562 AMD I86 F25M97S2 4199MHz FPU
  Processor2: 10880562 AMD I86 F25M97S2 4199MHz FPU
  Processor3: 10880562 AMD I86 F25M97S2 4199MHz FPU
  Processor4: 10880562 AMD I86 F25M97S2 4199MHz FPU
  ```

- [`qnx/tools/replytimeout.c`](../qnx/tools/replytimeout.c) from this repository.

## 1. The question

A truck's controller runs every 10 ms at priority 55. It may ask the learned
predictor, a process of its own at priority 12, for an estimate, but it must not wait
for it longer than 2 ms; without an answer by then, it uses a simpler estimate. Our
first version did this the usual way, with a `MsgSend()` and a timeout. In
`replytimeout.c` it is the client's call:

```c
        uint64_t to = (uint64_t)timeout_us * 1000ull;

        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, NULL, &to, NULL);
        return MsgSend(coid, buf, 8, buf, 8) == -1 ? errno : 0;
```

`TimerTimeout()` arms a timeout for the next kernel call of the same thread, here the
`MsgSend()`. `_NTO_TIMEOUT_SEND` covers the time until the server receives the message
(the client is SEND-blocked), and `_NTO_TIMEOUT_REPLY` the time from then until the
server replies (REPLY-blocked). When the timeout expires, the call fails with
`ETIMEDOUT`. The documentation of
[`TimerTimeout()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/timertimeout.html)
names one exception:

> MsgSend*() doesn't unblock if the server has already received the message via
> MsgReceive*() **and** has specified _NTO_CHF_UNBLOCK in the flags argument to its
> ChannelCreate() call. In this case, the server doesn't want the client to unblock on
> its own; instead, the kernel sends an unblock pulse to the server, and it's up to the
> server to do a MsgReply*() or MsgError().

The server's channel, like the predictor's, does not have that flag (unless you give
`-u`). It has another one:

```c
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | (unblock_flag ? _NTO_CHF_UNBLOCK : 0));
```

Without `_NTO_CHF_FIXED_PRIORITY`, a thread that receives a message takes the
priority of the thread that sent it, so a request from 55 would lift the server to 55.
With it, "Receiving threads won't change their priorities to those of the sending
threads"
([`ChannelCreate()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html)).
The platoon needs that: the learned predictor has to stay below every thread that keeps
the trucks apart, whoever asks it.

So the question is: with a load at 15, between the server and the client, does every
request still end within about 2 ms, answered or with `ETIMEDOUT`?

## 2. The rest of the program

The server receives, works for `-w` µs (20 by default) and replies:

```c
    fifo(12);
    while (!atomic_load(&stop)) {
        rcvid_t rcvid = MsgReceive(chid, msg, sizeof(msg), NULL);
        int64_t t0 = now_ns();

        if (rcvid <= 0) continue; /* an error, or a pulse (an unblock pulse with -u) */
        /* ... with -s, once: sleep for -d ms first (see 4.2) ... */
        while (now_ns() - t0 < work_us * 1000) continue;
        MsgReply(rcvid, EOK, msg, 8);
    }
```

Each load thread waits until 1 s after the start and then spins at priority 15 for
`-d` ms (3000 by default):

```c
    fifo(15);
    sleep_until(t_start + 1000000000LL);
    end = now_ns() + load_ms * 1000000LL;
    while (now_ns() < end) continue;
```

The client is the program's main thread. It calls every 10 ms on an absolute timer
(`clock_nanosleep()` with `TIMER_ABSTIME` on `CLOCK_MONOTONIC`), measures each call,
and skips the calls that it missed while it was blocked:

```c
        sleep_until(t);
        t0 = now_ns();
        err = call();
        dt = now_ns() - t0;
        /* ... count it, print it if dt is more than twice the bound ... */
        while (t + 10000000LL < now_ns()) t += 10000000LL;
```

In the platoon, the controller and the predictor are separate processes. Here both
sides are in one process, which keeps the program short; the client connects to its
own process's channel with `ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0)`.

## 3. Build it and copy it to the target

On your development host:

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o replytimeout qnx/tools/replytimeout.c
scp replytimeout qnxuser@TARGET:/tmp/
```

## 4. Run it

The program sets `SCHED_FIFO` priorities, so it runs as root. Each run takes 5 s. Give
`-n` the number of CPUs of your target; ours has 4. While the load runs, nothing below
priority 15 gets a CPU: not the shell you type in, nor, on our target, the SSH server,
whose threads run at priority 10. The terminal stops for 3 s and then goes on.

The outputs below are from our guest with nothing else running on it.

### 4.1 A load on every CPU

```
$ sudo /tmp/replytimeout -n 4 -p
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
load:   4 threads at SCHED_FIFO 15 from 1.000 s to 4.000 s
call at 1.001 s took 3000.115 ms: Connection timed out
199 calls: 198 answered, 1 timed out, 0 other errors; longest 3000.115 ms (call at 1.001 s)
probe at 2.501 s:
  thread 1  client  priority 55  REPLY-blocked
  thread 2  server  priority 12  READY
  thread 3  load    priority 15  RUNNING
  thread 4  load    priority 15  READY
  thread 5  load    priority 15  RUNNING
  thread 6  load    priority 15  RUNNING
  thread 7  probe   priority 30  REPLY-blocked
```

The request at 1.001 s, just after the load began, found the server waiting in
`MsgReceive()`. It did not end after 2 ms. It ended when the load was over, 3 s later,
and then with `ETIMEDOUT` (`Connection timed out`). The client made no other request
in that time, so the summary counts only the calls it made. We ran it three times;
each time one request did the same, for 3000.115, 3000.103 and 2990.132 ms.

The last lines come from the probe (`-p`), a thread at priority 30, above the load.
Halfway through the load it asks procfs for the state of every thread of the process:

```c
    if ((fd = open("/proc/self/ctl", O_RDONLY)) == -1) {
        /* ... */
    }
    for (tid = 1; len < sizeof(probe_out) - 80; tid = st.tid + 1) {
        memset(&st, 0, sizeof(st));
        st.tid = tid; /* this thread, or the next one that exists */
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof(st), NULL) != EOK) break;
        len += (size_t)snprintf(probe_out + len, sizeof(probe_out) - len,
                                "  thread %d  %-6s  priority %2u  %s\n", (int)st.tid,
                                role(st.tid), st.priority, state_name(st.state));
    }
```

`/proc/self/ctl` is the process's own entry in procfs. `DCMD_PROC_TIDSTATUS` fills a
`debug_thread_t` (`<sys/procfs.h>`) for the thread whose id is in `st.tid`, or for the
next one that exists, so the loop visits every thread. Its `state` is one of the
`STATE_*` values of `<sys/states.h>`; `state_name()` gives the names above. The probe
keeps its text in memory, and the main thread prints it after the summary. Why not
`pidin`? A shell, and what it starts, run below the load; and a `pidin` that we had
started above it, before the load, showed us nothing until the load was over. The
probe starts no process and needs nothing that runs below the load.

The client was REPLY-blocked: for the kernel, its request had been received. The
server was READY: it could run, but it had not run since the request came, because the
load took every CPU. (One load thread is READY rather than RUNNING because the probe
had its CPU; the probe itself is REPLY-blocked in its `devctl()`, which the process
manager answers.) The timeout was 2 ms; 1.5 s after it, the client was still waiting.

### 4.2 Three cases where the bound holds

A server that is slow: no load (`-n 0`), and each request takes the server 5 ms of work
(`-w 5000`), more than the bound.

```
$ sudo /tmp/replytimeout -n 0 -w 5000
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
499 calls: 0 answered, 499 timed out, 0 other errors; longest 3.086 ms (call at 4.670 s)
```

As in 4.1, each request found the server waiting in `MsgReceive()`, and the client was
REPLY-blocked; but this time the server ran, working on the request. Every request
ended with `ETIMEDOUT`, the longest after 3.086 ms: a timeout ends a little after its
bound, here by up to about 1 ms, but it ends. ("answers at once" in the first line
means: without the sleep of `-s`.)

A server that is blocked rather than starved: with `-s` there is no load, and the
server sleeps for 3 s after it has received the request that comes 1 s after the
start. That request times out REPLY-blocked; the ones after it, until the server is
back, time out SEND-blocked.

```
$ sudo /tmp/replytimeout -s -p
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, sleeps after the request at 1 s
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
499 calls: 199 answered, 300 timed out, 0 other errors; longest 3.587 ms (call at 1.791 s)
probe at 2.501 s:
  thread 1  client  priority 55  SEND-blocked
  thread 2  server  priority 12  NANOSLEEP
  thread 3  probe   priority 30  REPLY-blocked
```

300 requests timed out, none after more than 3.6 ms. The probe caught one of the
later ones, SEND-blocked, with the server asleep.

A server that has a CPU: one CPU is left without load (`-n 3` on our 4).

```
$ sudo /tmp/replytimeout -n 3
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
load:   3 threads at SCHED_FIFO 15 from 1.000 s to 4.000 s
499 calls: 499 answered, 0 timed out, 0 other errors; longest 1.054 ms (call at 1.791 s)
```

Every request was answered, the slowest in 1.054 ms: the server ran on the free CPU.

### 4.3 With `_NTO_CHF_UNBLOCK`

```
$ sudo /tmp/replytimeout -u -n 4 -p
server: channel with _NTO_CHF_FIXED_PRIORITY | _NTO_CHF_UNBLOCK, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a MsgSend every 10 ms, TimerTimeout 2000 us
load:   4 threads at SCHED_FIFO 15 from 1.000 s to 4.000 s
call at 1.001 s took 3000.146 ms: answered
199 calls: 199 answered, 0 timed out, 0 other errors; longest 3000.146 ms (call at 1.001 s)
probe at 2.501 s:
  thread 1  client  priority 55  REPLY-blocked
  thread 2  server  priority 12  READY
  thread 3  load    priority 15  RUNNING
  thread 4  load    priority 15  READY
  thread 5  load    priority 15  RUNNING
  thread 6  load    priority 15  RUNNING
  thread 7  probe   priority 30  REPLY-blocked
```

Here the long wait is what the documentation describes: the server had received the
request, the channel has `_NTO_CHF_UNBLOCK`, and so the client waits until the server
replies. Our server does nothing with the unblock pulse; it replies when it next runs,
after the load. The probe saw the same states as in 4.1, and the wait was as long. Only
the end differs: here the client got the answer, in 4.1 `ETIMEDOUT`.

### 4.4 What this tells us

Only one case broke the bound: the request reached the server while it waited in
`MsgReceive()`, and then the server got no CPU at all. From the client's side, that
request went straight to REPLY-blocked; [`MsgSend()`](https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsend.html)
says of the SEND-blocked state: "If a thread is waiting to receive the message, this
state is skipped and the calling thread goes directly to STATE_REPLY." The channel had
no `_NTO_CHF_UNBLOCK`, and still the timeout did not let the client go until the
server had run: the probe saw the client REPLY-blocked and the server READY, long
after the deadline. The call then failed with `ETIMEDOUT`, so the timeout had
expired; it just could not end the wait. With a server that ran (the slow one) or that
was blocked (`-s`), the same REPLY-blocked wait ended on time.

We have not looked inside the kernel, and we cannot say why. We have seen it only on
this target, a QEMU guest; we have not tried hardware. But the lesson for the design
does not depend on the reason: a bound on a wait has to hold when the other side gets
no CPU at all, and we had tried ours only with a predictor that was slow. A channel
without priority inheritance, below the client, is exactly what lets the other side be
starved.

## 5. A wait that stays bounded

The fix keeps the `MsgSend()` but takes it out of the client's thread. A helper thread
at the client's priority sends the request, without a timeout, and waits as long as
the server takes. The client hands the request to the helper and waits for the answer
on a condition variable, with a deadline (`-c`):

```c
/* -c: makes the client's calls, as long as each takes */
static void *helper(void *arg)
{
    char buf[64];
    uint32_t done = 0, s;

    (void)arg;
    fifo(55);
    for (;;) {
        pthread_mutex_lock(&mx);
        while (!busy || req_seq == done) pthread_cond_wait(&cv, &mx);
        s = req_seq;
        pthread_mutex_unlock(&mx);
        MsgSend(coid, buf, 8, buf, 8);
        pthread_mutex_lock(&mx);
        done = rep_seq = s;
        busy = 0;
        pthread_cond_broadcast(&cv);
        pthread_mutex_unlock(&mx);
    }
    return NULL;
}
```

and in the client's `call()`:

```c
    pthread_mutex_lock(&mx);
    if (busy) {
        pthread_mutex_unlock(&mx);
        return EBUSY;
    }
    req_seq = ++seq;
    busy = 1;
    pthread_cond_broadcast(&cv);
    to_timespec(now_ns() + timeout_us * 1000, &deadline);
    while (rep_seq != seq && rc == 0) rc = pthread_cond_timedwait(&cv, &mx, &deadline);
    answered = rep_seq == seq;
    pthread_mutex_unlock(&mx);
    return answered ? 0 : ETIMEDOUT;
```

The deadline is a timer of the client's own thread. When it expires, the client is
ready again at 55, whatever the server does; it then needs the mutex, which the
helper, also at 55, holds only for a few lines. Three details:

- **The clock.** The condition variable is set up with `pthread_condattr_setclock()`
  for `CLOCK_MONOTONIC`, the clock of the deadline. By default it would use
  `CLOCK_REALTIME`, and a change of the time of day would move the deadline.
- **One request at a time.** While the helper still waits for an earlier answer
  (`busy`), the client does not wait at all: the call counts as not waited for and the
  client goes on. A starved server finds one request when it runs again, not a queue of
  old ones.
- **The loop.** `pthread_cond_timedwait()` may return before the answer is there
  (another thread's broadcast, or a spurious wake-up), so the client checks again,
  until the answer has come, the deadline has passed (`ETIMEDOUT`) or an error.

The mutex uses priority inheritance (`PTHREAD_PRIO_INHERIT`). Both threads have the
same priority here, so it changes nothing in this program; it matters as soon as one
of them has a lower one.

With the load on every CPU again:

```
$ sudo /tmp/replytimeout -c -n 4 -p
server: channel with _NTO_CHF_FIXED_PRIORITY, SCHED_FIFO 12, answers at once
client: SCHED_FIFO 55, a call every 10 ms through a helper thread, waiting at most 2000 us on a condition variable
load:   4 threads at SCHED_FIFO 15 from 1.000 s to 4.000 s
499 calls: 198 answered, 1 timed out, 300 not waited for (the helper was still busy), 0 other errors; longest 2.992 ms (call at 1.001 s)
probe at 2.501 s:
  thread 1  client  priority 55  NANOSLEEP
  thread 2  server  priority 12  READY
  thread 3  helper  priority 55  REPLY-blocked
  thread 4  load    priority 15  RUNNING
  thread 5  load    priority 15  RUNNING
  thread 6  load    priority 15  RUNNING
  thread 7  load    priority 15  READY
  thread 8  probe   priority 30  REPLY-blocked
```

Every call ended within 3 ms. The call at 1.001 s waited for its 2 ms and timed out.
Its request stayed with the helper, which the probe saw REPLY-blocked on the starved
server, as the client was in 4.1. The 300 calls after it, until the load was over,
found the helper busy and did not wait at all. The client made all its 499 calls, and
between them it slept until its next period (NANOSLEEP), as a control loop should. A
second run gave the same counts; its longest call took 2.934 ms.

## 6. In the platoon

The truck's controller now asks the predictor this way: its `pred_call()` is `call()`
above, and the truck's `pred` thread, at the controller's priority, is `helper()`
(`qnx/truck/truck.c`). As before, without an answer within 2 ms, the controller counts
a timeout and uses its fallback estimate.

Experiment P4 puts the same kind of load on the platoon: four threads at 15, between
the predictor (12) and the controllers (55), on every virtual CPU from 25 to 45 s. With
the first version, one controller in each such run was silent for the whole load
([RESULTS.md](RESULTS.md), section 1). With this one, in `p4_hog15_s1` no controller's
latest proposal was ever older than 5.6 ms during the load (the supervisor takes over
at 50 ms), and each controller counted 2,000 predictor timeouts: one in every period
of the load. (The other run at 15, `p4_hog15_s2`, is flagged in RESULTS.md: the host
held up the whole guest by as much as 80 ms during it, inside and outside the load.)

The truck's supervisor still reads its radar and writes its command with a
`TimerTimeout()` of 5 ms on each call. There the server is the world's resource
manager, whose channel keeps priority inheritance: while it serves the supervisor, it
runs at the supervisor's priority, 60. A load that starved it would starve the
supervisor first.
