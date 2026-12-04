-- Logs the average frame rate over the next FPS_SECONDS (default 5) as "[fps] <FPS_LABEL> ...". FPS_LABEL and
-- FPS_SECONDS are put in front of this. os.clock is wall time under the Windows C runtime.
local label, seconds = FPS_LABEL or "", FPS_SECONDS or 5
local start, frames, done = nil, 0, false
re.on_frame(function()
    if done then return end
    local now = os.clock()
    if start == nil then start = now return end
    frames = frames + 1
    if now - start >= seconds then
        done = true
        log.info(string.format("[fps] %s %.1f fps %.2f ms (%d frames in %.2f s)", label, frames / (now - start), (now - start) * 1000 / frames, frames, now - start))
    end
end)
