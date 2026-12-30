--!strict
-- Checks a standalone Luau build: typed modules load, hot functions compile to native code between frames without changing
-- their results, threads run, and plugins share LÖVR's copy of Luau.  Run it with `lovr test/luau`.
local kernel = require('kernel')
local sum = require('marked')

local compiled = 0
local log = lovr.log
lovr.log = function(message: string, level: string, tag: string?)
  if tag == 'LUAU' then
    compiled += tonumber(string.match(message, '^compiled (%d+)') or '0') :: number
  end
  log(message, level, tag)
end

local steps = 100000
local expected = 0
local frame = 0

function lovr.load()
  assert(sum({ 1, 2, 3 }) == 6)

  local thread = lovr.thread.newThread([[
    require('lovr.filesystem')
    local kernel = require('kernel')
    require('lovr.thread').getChannel('result'):push(kernel.integrate(...))
  ]])
  thread:start(steps)
  thread:wait()
  assert(not thread:getError(), thread:getError())
  assert(lovr.thread.getChannel('result'):pop() == kernel.integrate(steps), 'the thread computed another result')

  require('http')

  -- A connect event is a table that the plugin creates, and collecting it frees memory across the plugin boundary.
  local enet = require('enet') :: any
  local server = enet.host_create('127.0.0.1:0')
  local client = enet.host_create()
  client:connect(server:get_socket_address())
  local event = nil
  for _ = 1, 200 do
    client:service(0)
    event = server:service(10)
    if event then break end
  end
  assert(event and event.type == 'connect', 'no connect event')
  event = nil
  client:destroy()
  server:destroy()
  collectgarbage('collect')
end

function lovr.update()
  frame += 1
  local result = kernel.integrate(steps)

  if frame == 1 then
    expected = result
  else
    assert(result == expected, 'native code changed a result')
  end

  -- The first frame runs interpreted, and its hot functions compile before the second.
  if frame >= 3 and compiled > 0 then
    print('passed')
    lovr.event.quit(0)
  end

  assert(frame < 10, 'no hot function was compiled to native code')
end
