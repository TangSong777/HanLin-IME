# Health requests never open an input session. Use an isolated host for stress tests.
param(
    [ValidateRange(1, 30)] [int]$Clients = 6,
    [string]$PipePrefix = 'HanLinIme'
)
$ErrorActionPreference = 'Stop'
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$session = [Diagnostics.Process]::GetCurrentProcess().SessionId
foreach ($version in 2, 3) {
    $name = "$PipePrefix.$version.$session.$sid"
    $request = [byte[]]::new($(if ($version -eq 2) { 40 } else { 48 }))
    $request[0] = $version
    $request[4] = 12 # Command::Health
    foreach ($phase in 'before request', 'after reply') {
        $held = [Collections.Generic.List[IO.Pipes.NamedPipeClientStream]]::new()
        $probe = [IO.Pipes.NamedPipeClientStream]::new('.', $name, 'InOut', 'Asynchronous')
        try {
            $setup = [Diagnostics.Stopwatch]::StartNew()
            for ($i = 0; $i -lt $Clients; ++$i) {
                $pipe = [IO.Pipes.NamedPipeClientStream]::new('.', $name, 'InOut', 'Asynchronous')
                $held.Add($pipe)
                $pipe.Connect(400)
                if ($phase -eq 'after reply') {
                    $pipe.Write($request, 0, $request.Length)
                    $first = [byte[]]::new(1)
                    $read = $pipe.ReadAsync($first, 0, 1)
                    if (!$read.Wait(400) -or $read.Result -ne 1 -or $first[0] -ne $version) {
                        throw 'Missing first reply'
                    }
                }
            }
            $clock = [Diagnostics.Stopwatch]::StartNew()
            $probe.Connect(400)
            $probe.Write($request, 0, $request.Length)
            $reply = [byte[]]::new(128)
            $read = $probe.ReadAsync($reply, 0, $reply.Length)
            if (!$read.Wait(400) -or $read.Result -lt 40 -or $reply[0] -ne $version -or
                !($reply[4] -band 1) -or $clock.ElapsedMilliseconds -ge 400 -or
                $setup.ElapsedMilliseconds -ge 500) {
                throw "Blocked or expired health probe on v$version ($phase)"
            }
            "PASS v$version $Clients stalled clients $phase, probe $($clock.ElapsedMilliseconds) ms"
        } finally {
            foreach ($pipe in $held) { $pipe.Dispose() }
            $probe.Dispose()
        }
    }
}
