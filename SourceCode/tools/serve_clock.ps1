$mutex = [Threading.Mutex]::new($false,'Local\FreeRTOS_Study_Beijing_Clock')
try { $owner = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $owner = $true }
if (!$owner) { $mutex.Dispose(); exit }
try { & python.exe "$PSScriptRoot/swd_clock.py" } finally { $mutex.ReleaseMutex(); $mutex.Dispose() }
