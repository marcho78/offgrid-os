-- Snake: 20 FPS 2D Canvas arcade game with Trackball/WASD/Touch & persistent high score

local COLS = 30
local ROWS = 17
local CELL = 10
local OX = 10
local OY = 26

local COL_BG     = 0x0A0E10
local COL_BOARD  = 0x12191D
local COL_GRID   = 0x192328
local COL_BORDER = 0x28373E
local COL_HEAD   = 0x5AD7F0
local COL_BODY   = 0x2692A8
local COL_TAIL   = 0x175E6E
local COL_FOOD   = 0xFFA43A
local COL_TEXT   = 0xECF1F3
local COL_MUTED  = 0x7D8E94
local COL_ALERT  = 0xFF6B6B

local snake = {}
local dir_x, dir_y = 1, 0
local next_dx, next_dy = 1, 0
local food_x, food_y = 20, 8
local score = 0
local best = 0
local dead = false
local paused = false
local accum_ms = 0
local pulse = 0

local function load_best()
  local raw = lily.fs.read("highscore.txt")
  local n = tonumber(raw)
  if n and n > 0 then
    best = math.floor(n)
  end
end

local function save_best()
  lily.fs.write("highscore.txt", tostring(best))
end

local function spawn_food()
  for _ = 1, 80 do
    local fx = math.random(0, COLS - 1)
    local fy = math.random(0, ROWS - 1)
    local hit = false
    for i = 1, #snake do
      if snake[i].x == fx and snake[i].y == fy then
        hit = true
        break
      end
    end
    if not hit then
      food_x, food_y = fx, fy
      return
    end
  end
end

local function reset_game()
  snake = {
    { x = 10, y = 8 },
    { x = 9,  y = 8 },
    { x = 8,  y = 8 },
    { x = 7,  y = 8 },
  }
  dir_x, dir_y = 1, 0
  next_dx, next_dy = 1, 0
  score = 0
  dead = false
  paused = false
  accum_ms = 0
  spawn_food()
end

local function set_dir(dx, dy)
  if dead then
    reset_game()
    return
  end
  if paused then
    paused = false
  end
  if dx == -dir_x and dy == -dir_y then return end
  next_dx, next_dy = dx, dy
end

local function step_ms()
  local ms = 145 - score * 4
  if ms < 65 then ms = 65 end
  return ms
end

function on_init()
  math.randomseed(lily.sys.millis())
  load_best()
  lily.gfx.open()
  lily.sys.set_tick_ms(45)
  reset_game()
end

function on_trackball(dir)
  if dir == "up" then set_dir(0, -1)
  elseif dir == "down" then set_dir(0, 1)
  elseif dir == "left" then set_dir(-1, 0)
  elseif dir == "right" then set_dir(1, 0)
  elseif dir == "click" then
    if dead then reset_game() else paused = not paused end
  end
end

function on_key(key)
  local k = string.lower(key or "")
  if k == "w" then set_dir(0, -1)
  elseif k == "s" then set_dir(0, 1)
  elseif k == "a" then set_dir(-1, 0)
  elseif k == "d" then set_dir(1, 0)
  elseif k == " " or k == "enter" then
    if dead then reset_game() else paused = not paused end
  end
end

function on_touch(x, y, kind)
  if kind ~= "down" then return end
  if dead then
    reset_game()
    return
  end
  local dx = x - 160
  local dy = y - 110
  if math.abs(dx) > math.abs(dy) then
    set_dir(dx > 0 and 1 or -1, 0)
  else
    set_dir(0, dy > 0 and 1 or -1)
  end
end

function on_tick(dt)
  pulse = (pulse + 1) % 20
  if dead or paused then return end
  accum_ms = accum_ms + dt
  local step = step_ms()
  if accum_ms < step then return end
  accum_ms = accum_ms - step

  dir_x, dir_y = next_dx, next_dy
  local nx = snake[1].x + dir_x
  local ny = snake[1].y + dir_y

  if nx < 0 or nx >= COLS or ny < 0 or ny >= ROWS then
    dead = true
    lily.audio.beep(220, 160)
    return
  end
  for i = 1, #snake do
    if snake[i].x == nx and snake[i].y == ny then
      dead = true
      lily.audio.beep(220, 160)
      return
    end
  end

  table.insert(snake, 1, { x = nx, y = ny })
  if nx == food_x and ny == food_y then
    score = score + 1
    if score > best then
      best = score
      save_best()
    end
    lily.audio.beep(980, 45)
    spawn_food()
  else
    table.remove(snake)
  end
end

function on_draw()
  local g = lily.gfx
  g.clear(COL_BG)

  -- Top HUD
  g.text(10, 8, string.format("SNAKE  SCORE %d", score), COL_HEAD, 1)
  g.text(185, 8, string.format("BEST %d", best), COL_FOOD, 1)

  -- Arena frame
  g.round_rect(OX - 2, OY - 2, COLS * CELL + 4, ROWS * CELL + 4, 4, COL_BORDER, false)
  g.rect(OX, OY, COLS * CELL, ROWS * CELL, COL_BOARD, true)

  -- Subtle grid dots
  for gx = 1, COLS - 1 do
    for gy = 1, ROWS - 1 do
      if (gx % 3 == 0) and (gy % 3 == 0) then
        g.pixel(OX + gx * CELL, OY + gy * CELL, COL_GRID)
      end
    end
  end

  -- Pulsing food
  local fx = OX + food_x * CELL + 5
  local fy = OY + food_y * CELL + 5
  local fr = (pulse < 10) and 4 or 3
  g.circle(fx, fy, fr, COL_FOOD, true)

  -- Snake body
  for i = #snake, 1, -1 do
    local seg = snake[i]
    local px = OX + seg.x * CELL + 1
    local py = OY + seg.y * CELL + 1
    local col = (i == 1) and COL_HEAD or ((i == #snake) and COL_TAIL or COL_BODY)
    g.round_rect(px, py, CELL - 2, CELL - 2, 2, col, true)
  end

  -- Bottom hint
  g.text(10, 206, "Ball/WASD: Move  Click: Pause  Hold: Exit", COL_MUTED, 1)

  if paused and not dead then
    g.round_rect(96, 86, 128, 42, 8, 0x151B1E, true)
    g.round_rect(96, 86, 128, 42, 8, COL_HEAD, false)
    g.text(124, 96, "PAUSED", COL_HEAD, 2)
    g.text(114, 116, "Click to resume", COL_TEXT, 1)
  elseif dead then
    g.round_rect(76, 76, 168, 62, 8, 0x151B1E, true)
    g.round_rect(76, 76, 168, 62, 8, COL_ALERT, false)
    g.text(106, 86, "GAME OVER", COL_ALERT, 2)
    g.text(102, 108, string.format("Score %d  Best %d", score, best), COL_TEXT, 1)
    g.text(104, 122, "Click / Space retry", COL_MUTED, 1)
  end

  g.present()
end
