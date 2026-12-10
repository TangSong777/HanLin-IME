-- Keep literal input visible in the preedit. Digits and configured punctuation
-- can enter the speller; `tail` starts at the first unsupported character and
-- holds the input for the next segment. Selected segments accumulate in `buffer`
-- rather than committed immediately, so `woshi4yang` stays visibly composed
-- as `我是4yang` while `yang` is still being selected.
local keypad_input = {}
local literal_search_property = "weasel_keypad_literal_search_key"

-- 每次挂载方案时各自缓存页大小。
local function get_page_size(env)
  if not env.page_size then
    local n = env.engine.schema.config:get_int("menu/page_size") or 5
    env.page_size = math.max(1, n)
  end
  return env.page_size
end

local keypad_literals = {
  KP_0 = "0", KP_1 = "1", KP_2 = "2", KP_3 = "3", KP_4 = "4",
  KP_5 = "5", KP_6 = "6", KP_7 = "7", KP_8 = "8", KP_9 = "9",
  KP_Divide = "/", KP_Multiply = "*", KP_Subtract = "-", KP_Add = "+",
  KP_Decimal = ".",
}

-- Ordinary punctuation joins the same deferred composition as keypad input.
-- Apostrophe remains the pinyin syllable separator. The key binder, which
-- follows this processor and owns unshifted minus/equal while a menu exists.
local punctuation_literals = {
  exclam = "!", quotedbl = '"', numbersign = "#", dollar = "$",
  percent = "%", ampersand = "&", parenleft = "(", parenright = ")",
  asterisk = "*", plus = "+", comma = ",", minus = "-", period = ".",
  slash = "/", colon = ":", semicolon = ";", less = "<", equal = "=",
  greater = ">", question = "?", at = "@", bracketleft = "[",
  backslash = "\\", bracketright = "]", asciicircum = "^", underscore = "_",
  grave = "`", braceleft = "{", bar = "|", braceright = "}", asciitilde = "~",
}
local function punctuation_value(repr)
  -- Shift may remain in Rime's representation of an already translated
  -- printable keysym. Never capture Ctrl/Alt/Super shortcuts.
  return punctuation_literals[repr:gsub("^Shift%+", "")]
end

-- 标点形态完全由模式决定，不再有“数字后保持 ASCII”的例外。
--
-- 之前实现的 digit_separators 例外（数字后的 , . : 保持 ASCII，以保住 123.4 与
-- 192.168.1.1）按需求去掉了：中文模式下主键盘标点一律给中文标点，英文模式交给
-- 宿主给英文标点。需要打小数点时用小键盘的 KP_Decimal，它仍然输出 ASCII 的 "."。
local function remember_commit(env, text)
  env.last_commit = text
end

-- Rime uses byte offsets; editing must step over whole UTF-8 codepoints.
local function next_pos(text, pos)
  if pos >= #text then return #text end
  return (utf8.offset(text, 2, pos + 1) or (#text + 1)) - 1
end
local function prev_pos(text, pos)
  if pos <= 0 then return 0 end
  return (utf8.offset(text, -1, pos + 1) or 1) - 1
end
local function leading_literals(text)
  local last = 0
  while last < #text do
    local following = next_pos(text, last)
    local char = text:sub(last + 1, following)
    if char:match("^[A-Za-z']$") then break end
    last = following
  end
  return last > 0 and text:sub(1, last) or nil
end
local function insert_at(text, position, value)
  return text:sub(1, position) .. value .. text:sub(position + 1)
end
local function erase_at(text, position)
  return text:sub(1, position) .. text:sub(next_pos(text, position) + 1)
end

local function is_letter_or_apostrophe(key_repr)
  return key_repr:match("^[A-Za-z]$")
      or key_repr:match("^Shift%+[A-Za-z]$")
      or key_repr == "apostrophe"
end

local function letter_value(key_repr)
  if key_repr == "apostrophe" then
    return "'"
  end
  return key_repr:match("([A-Za-z])$") or key_repr
end

function keypad_input.init(env)
  env.page_size = nil
  env.tail = ""
  env.tail_cursor = 0
  env.buffer = ""
  env.raw_buffer = ""
  env.selections = {}
  env.literal_only = false
  env.shift_armed = false
  env.transitioning = false
  -- 最近一次提交的字面量。Lua 处理器读不到文档里已有的内容，只能自己记。
  env.last_commit = nil
  local context = env.engine.context

  local config = env.engine.schema.config
  env.dynamic_symbols = config.get_bool and config:get_bool("speller/enable_dynamic_symbols")
  local search_key = env.dynamic_symbols and
      (config:get_string("key_binder/search") or config:get_string("search/key") or "`")
  local literal_search_active = false
  local function set_literal_search_key(input)
    local active = search_key and search_key ~= "" and input:sub(1, 2) ~= "cC" and
        input:find(search_key, 1, true) ~= nil or false
    if active ~= literal_search_active then
      literal_search_active = active
      context:set_property(literal_search_property, active and "1" or "")
    end
  end

  env.quote_side = {}
  local punctuation = {half_shape = {}, full_shape = {}}
  env.punctuation = function(repr)
    local value = punctuation_value(repr) or (repr == "apostrophe" and "'")
    if not value then return nil end
    if context.get_option and context:get_option("ascii_punct") then return value end
    if value == "/" or not config.get_string then return value end
    local shape = context.get_option and context:get_option("full_shape") and "full_shape" or "half_shape"
    local mappings = punctuation[shape]
    local mapped = mappings[value]
    if not mapped then
      local path = "punctuator/" .. shape .. "/" .. value
      mapped = config:get_string(path)
      if not mapped or mapped == "" then
        local opening = config:get_string(path .. "/pair/@0")
        local closing = config:get_string(path .. "/pair/@1")
        mapped = opening and closing and {opening, closing} or value
      end
      mappings[value] = mapped
    end
    if type(mapped) == "string" then return mapped end
    local close = env.quote_side[value]
    env.quote_side[value] = not close
    return close and mapped[2] or mapped[1]
  end

  local function publish_tail()
    -- The Weasel UI combines native preedit with a deferred suffix or prefix.
    context:set_property("weasel_keypad_suffix", env.tail)
    local active_cursor = env.tail_cursor == 0 and
        (context.caret_pos or #(context.input or "")) < #(context.input or "")
    context:set_property("weasel_keypad_cursor", active_cursor and "-1" or tostring(env.tail_cursor))
    context:set_property("weasel_keypad_prefix", env.buffer)
    context:set_property("weasel_keypad_literal_only", env.literal_only and "1" or "")
    context:set_property("weasel_keypad_prefix_cursor", env.prefix_cursor and tostring(env.prefix_cursor) or "")
  end
  env.publish_tail = publish_tail

  local function clear_tail()
    env.tail = ""
    env.tail_cursor = 0
    publish_tail()
  end
  env.clear_tail = clear_tail

  local function clear_virtual_state()
    env.tail = ""
    env.tail_cursor = 0
    env.buffer = ""
    env.raw_buffer = ""
    env.selections = {}
    env.literal_only = false
    env.prefix_cursor = nil
    publish_tail()
  end
  env.clear_virtual_state = clear_virtual_state

  local function replace_active_input(input)
    -- Context:clear() immediately invokes update_notifier.  While the first
    -- keypad literal is being moved into the virtual suffix, that callback must
    -- not mistake the temporary empty context for a user cancellation and
    -- erase the suffix.  Keep the whole replacement atomic from Lua's view.
    env.transitioning = true
    context:clear()
    set_literal_search_key(input)
    if input ~= "" then
      context:push_input(input)
    end
    env.transitioning = false
  end
  env.replace_active_input = replace_active_input

  env.learn_selections = function()
    if not context.get_option or not context.set_option then return end
    local old_dumb = context:get_option("dumb")
    local old_auto = context:get_option("_auto_commit")
    env.transitioning = true
    context:set_option("dumb", true)
    context:set_option("_auto_commit", false)
    for _, choice in ipairs(env.selections) do
      context:clear()
      context:push_input(choice.raw)
      if context:has_menu() then
        local segment = context.composition:back()
        for i = 0, 127 do
          local candidate = segment:get_candidate_at(i)
          if not candidate then break end
          if candidate.text == choice.text and candidate._end == #choice.raw then
            context:select(i)
            context:commit() -- emits native dictionary-learning notification
            break
          end
        end
      end
    end
    context:clear()
    context:set_option("_auto_commit", old_auto)
    context:set_option("dumb", old_dumb)
    env.transitioning = false
  end

  -- Reopening a confirmed prefix restores its original spelling. This makes
  -- Home/Left/Backspace cross a selected-word boundary without losing text.
  env.reopen_prefix = function(position)
    local raw = env.raw_buffer .. (context.input or "") .. env.tail
    env.buffer, env.raw_buffer, env.selections = "", "", {}
    env.edit_raw(raw, position)
  end

  local function accept_current_candidate(candidate)
    -- A virtual buffer with no remaining tail is the final deferred segment.
    -- Otherwise the tail must begin with literal keypad digits and operators, followed by
    -- the next pinyin segment and (optionally) later keypad content.
    if env.tail == "" and env.buffer == "" then
      return false
    end
    if not context:has_menu() then
      return false
    end

    local literal, next_segment, remaining = "", "", ""
    if env.tail ~= "" then
      literal = leading_literals(env.tail)
      if not literal then
        return false
      end
      local rest = env.tail:sub(#literal + 1)
      next_segment = rest:match("^([A-Za-z']*)") or ""
      remaining = rest:sub(#next_segment + 1)
    end

    local selected = candidate or context:get_selected_candidate()
    if not selected or not selected.text or selected.text == "" then
      return false
    end

    -- A candidate can cover only part of the active pinyin. Preserve its
    -- unconverted remainder before advancing past the next keypad boundary.
    local input = context.input or ""
    local consumed = math.max(0, math.min(selected._end or #input, #input))
    if consumed == 0 then return false end
    env.selections[#env.selections + 1] = {
      raw = input:sub(1, consumed), text = selected.text
    }
    local pending_pinyin = input:sub(consumed + 1)
    if pending_pinyin ~= "" then
      env.buffer = env.buffer .. selected.text
      env.raw_buffer = env.raw_buffer .. input:sub(1, consumed)
      env.replace_active_input(pending_pinyin)
      publish_tail()
      return true
    end

    env.buffer = env.buffer .. selected.text .. literal
    env.raw_buffer = env.raw_buffer .. input:sub(1, consumed) .. literal
    env.tail = remaining
    -- The next real pinyin segment starts just before any future keypad tail.
    -- New letters therefore extend that segment, while new keypad digits and operators are
    -- inserted at the same visible cursor position.
    env.tail_cursor = 0
    env.transitioning = true
    context:clear()
    if next_segment ~= "" then
      context:push_input(next_segment)
    end
    env.transitioning = false

    if next_segment == "" and env.tail == "" then
      local output = env.buffer
      env.learn_selections()
      env.selections = {}
      env.buffer = ""
      env.raw_buffer = ""
      env.tail_cursor = 0
      publish_tail()
      -- Only the final selected segment reaches the application.  Earlier
      -- selections remain in the visible input bar and can never leak as a
      -- partial commit.
      env.engine:commit_text(output)
    else
      publish_tail()
    end
    return true
  end
  env.accept_current_candidate = accept_current_candidate

  local function normalize_tail()
    -- Removing the first keypad literal joins following letters back to the
    -- current pinyin segment.  This preserves normal editing semantics.
    local leading_letters = env.tail:match("^([A-Za-z']+)")
    if leading_letters and leading_letters ~= "" and context:is_composing() then
      context:push_input(leading_letters)
      env.tail = env.tail:sub(#leading_letters + 1)
      env.tail_cursor = math.max(0, env.tail_cursor - #leading_letters)
    end
  end
  env.normalize_tail = normalize_tail

  -- One editable coordinate space for all unconverted letters and literals.
  -- Keep the real Rime caret in the active segment, or at its end while the
  -- cursor is in the virtual suffix. Repartition only after actual edits.
  env.move_cursor = function(position)
    local length = #(context.input or "")
    env.prefix_cursor = position < 0 and env.buffer == env.raw_buffer and
        math.max(0, #env.buffer + position) or nil
    position = math.max(0, math.min(position, length + #env.tail))
    context.caret_pos = math.min(position, length)
    env.tail_cursor = math.max(0, position - length)
    publish_tail()
  end
  env.edit_raw = function(raw, position, calc)

    local original_position = position

    local previous_buffer, previous_raw = env.buffer, env.raw_buffer
    env.prefix_cursor = nil
    local leading = leading_literals(raw) or ""
    -- If deleting the entire first pinyin segment exposes leading literals,
    -- retain them with the confirmed prefix while the next segment is active.
    env.buffer = env.buffer .. leading
    env.raw_buffer = env.raw_buffer .. leading
    raw = raw:sub(#leading + 1)
    position = position - #leading
    -- calc 模式：运算符也属于活跃输入，交给计算器翻译器求值
    local active
    if calc then
      active = raw
    elseif env.dynamic_symbols and raw:sub(1, 2) ~= "cC" then
      active = raw
    else
      active = raw:match("^([A-Za-z'0-9]*)") or ""
    end
    env.tail = raw:sub(#active + 1)
    env.replace_active_input(active)
    if active == "" then
      -- An edit is never a commit. Keep exposed literal text in a real Rime
      -- composition so Escape/focus-loss and subsequent editing still work.
      local raw_literals = previous_raw .. leading .. env.tail
      -- Reopen a preceding confirmed word if deleting the final active word
      -- would otherwise leave it stranded outside Rime's composition.
      env.buffer, env.raw_buffer, env.tail = "", "", ""
      env.selections = {}
      if raw_literals:find("[A-Za-z']") then
        env.edit_raw(raw_literals, #previous_raw + original_position)
        return
      end
      env.literal_only = raw_literals ~= ""
      env.replace_active_input(raw_literals)
      context.caret_pos = math.max(0, math.min(#raw_literals, #previous_raw + original_position))
      env.publish_tail()
    else
      env.literal_only = false
      env.move_cursor(position)
    end
  end

  -- Escape, clicking elsewhere, schema changes, and focus loss cancel the
  -- composition.  Never let a held virtual buffer leak into an unrelated
  -- input.
  env.update_connection = context.update_notifier:connect(function(ctx)
    if env.transitioning or ctx:is_composing() then return end
    set_literal_search_key("")
    if env.tail ~= "" or env.buffer ~= "" or env.literal_only then
      clear_virtual_state()
    end
  end)
end

function keypad_input.func(key, env)
  local context = env.engine.context
  -- Lock is a state, not a shortcut modifier. Keep Ctrl/Alt/Super untouched.
  local key_repr = key:repr():gsub("CapsLock%+", ""):gsub("Lock%+", "")
  local has_virtual_input = env.tail ~= "" or env.buffer ~= "" or env.literal_only
  -- Plain letters only need this processor when editing mixed input.
  if not has_virtual_input and key_repr:match("^[a-z]$") then
    local raw = context.input or ""
    if not env.dynamic_symbols or not raw:find("[^A-Za-z'0-9 ]") then
      env.shift_armed = false
      return 2
    end
  end
  local bare = key_repr:gsub("Release%+", ""):gsub("^Shift%+", "")
  local calc_input = context.input or ""
  local wanxiang = env.engine.schema.schema_id == "wanxiang"
  local calc_mode = wanxiang and calc_input:sub(1, 1) == "V" or calc_input:sub(1, 2) == "cC"
  local mixed = has_virtual_input or
      (env.dynamic_symbols and not calc_mode and calc_input:find("[^A-Za-z'0-9 ]"))
  local shift = bare == "Shift_L" or bare == "Shift_R"
  if shift and mixed then
    if key:release() then
      if env.shift_armed and context.get_option then
        local output = env.raw_buffer .. (context.input or "") .. env.tail
        env.clear_virtual_state()
        context:clear()
        if output ~= "" then env.engine:commit_text(output) end
        context:set_option("ascii_mode", not context:get_option("ascii_mode"))
      end
      env.shift_armed = false
    else
      env.shift_armed = true
    end
    return 1
  end
  if not key:release() then env.shift_armed = false end
  if key:release() then return 2 end
  if context.get_option and context:get_option("ascii_mode") then return 2 end

  -- 万象的 V 计算器直接接收算式字符，数字选词仍用于普通拼音。
  if calc_mode then
    local calc_ch = nil
    -- 万象计算器也允许从主键盘输入算式，普通拼音的主键盘数字用于选词。
    if key_repr:match("^KP_(%d)$") then calc_ch = key_repr:match("^KP_(%d)$")
    elseif key_repr == "KP_Add" then calc_ch = "+"
    elseif key_repr == "KP_Subtract" then calc_ch = "-"
    elseif key_repr == "KP_Multiply" then calc_ch = "*"
    elseif key_repr == "KP_Divide" then calc_ch = "/"
    elseif key_repr == "KP_Decimal" then calc_ch = "."
    end
    if wanxiang and not calc_ch then
      local symbol = punctuation_value(key_repr)
      calc_ch = key_repr:match("^%d$") or (symbol and symbol:match("^[+%-%*/.%%%^()%[%],=]$"))
    end
    if calc_ch and env.tail == "" then
      local raw = calc_input
      local pos = math.max(0, math.min(context.caret_pos or #calc_input, #calc_input))
      env.edit_raw(insert_at(raw, pos, calc_ch), pos + #calc_ch, true)
      return 1
    end
  end
  if wanxiang and bare == "grave" and not context:is_composing() then
    env.edit_raw(string.char(96), 1, true)
    return 1
  end
  if wanxiang and calc_input:byte(1) == 96 then return 2 end
  if wanxiang and not calc_mode and (key_repr == "slash" or key_repr == "/") and context:is_composing() then
    if mixed then
      local output = env.buffer .. (context:get_commit_text() or calc_input) .. env.tail
      env.clear_virtual_state()
      context:clear()
      env.engine:commit_text(output .. "/")
    else
      context:commit()
      env.engine:commit_text("/")
    end
    return 1
  end
  -- 主键盘 1–5 选词，万象拼音中的 7/8/9/0 交给原生标调处理。
  local main_digit = key_repr:match("^(%d)$")
  if main_digit then
    if wanxiang and not mixed and not calc_mode and main_digit:match("[7890]") and
        calc_input:match("^[a-z][a-z'7890 ]*$") then
      local caret = context.caret_pos or #calc_input
      if caret > 0 and calc_input:sub(caret, caret):match("[a-z7890]") then return 2 end
    end
    local index = tonumber(main_digit) - 1
    if index < 0 then index = 9 end              -- 0 表示第 10 个
    if context:has_menu() then
      -- 有虚拟尾巴时，候选要先并入 buffer（数字在输入串之外，原生选择拿不到）。
      if env.tail ~= "" or env.buffer ~= "" or env.literal_only then
        local segment = context.composition:back()
        local page_size = get_page_size(env)
        local page_start = math.floor(segment.selected_index / page_size) * page_size
        local candidate = index < page_size and segment:get_candidate_at(page_start + index)
        if candidate and env.accept_current_candidate(candidate) then
          return 1
        end
        return 1
      end
      -- 普通拼音组合：数字已在 alphabet 里，Rime 的 selector 收不到，
      -- 必须在这里代为执行原生选择（否则按 1-9 只会吞键）。
      --
      -- 关键：1-9 是「当前页内的相对位置」，必须加上页偏移。
      -- 否则翻页后仍然会选到第一页的候选（与 RimeSelectCandidate 的算法一致：
      --   page_start = selected_index / page_size * page_size
      --   select(page_start + index)）
      local segment = context.composition:back()
      local page_size = get_page_size(env)
      local page_start = math.floor(segment.selected_index / page_size) * page_size
      -- 只接受「当前页可见」的选词编号。
      -- 否则按 6 会跳到下一页的第一个候选，与用户看到的候选框不符。
      if index >= page_size then return 1 end
      context:select(page_start + index)
      return 1
    end
    if context:is_composing() then return 1 end   -- 组合中无候选：吞掉，绝不进拼写
    -- 未组合：主键盘数字直接按字面上屏，落到下面的字面提交分支。
    -- 从前这里 return 2 把键交还 Rime，而 0-9 在 speller/alphabet 里，空输入时
    -- 按一下数字就会建起「1」这样的编码并弹出数字候选框；主键盘数字应当只上屏。
  end
  -- Shift+- （下划线）：
  --   组合中 -> 写进输入串 "_"（1 字符），不直接上屏，不参与组词。
  --   未组合 -> 不拦截，交还标点层按中文标点输出 "——"（与普通标点一致）
  if (bare == "underscore" or key_repr == "underscore" or key_repr == "_" or
      key_repr == "Shift+minus") and
      (context:has_menu() or context:is_composing()) then
    -- 写进输入串显示 "_"，不直接上屏。
    local input = context.input or ""
    local raw = input .. env.tail
    local position = env.tail_cursor > 0 and (#input + env.tail_cursor)
        or math.max(0, math.min(context.caret_pos or #input, #input))
    env.edit_raw(insert_at(raw, position, "_"), position + 1)
    return 1
  end

  -- 没有候选框（没输入过字母）时，小键盘字符和标点都直接上屏。
  -- 有候选框时走下面的混合输入分支，塞进候选框。
  if not context:is_composing() then
    -- 标点直接提交配置里的形态：中文模式给中文标点，英文模式在函数开头已经
    -- 交还给宿主，所以这里不必再判断。从前把标点交给 punctuator（return 2），
    -- 但实测 punctuator 并不提交它 —— 键被吃掉、字符留在 input 里，既没上屏
    -- 也没候选框，逗号就这样“消失”了。
    local literal = keypad_literals[key_repr] or env.punctuation(key_repr) or key_repr:match("^[0-9]$")
    if literal then
      env.clear_virtual_state()
      env.engine:commit_text(literal)
      remember_commit(env, literal)
      return 1
    end
  end
  -- 主键盘 -/= 的分工：
  --   =  : 始终翻下一页（有候选时）
  --   -  : 已翻页（不在第 1 页）时翻回上一页；仍在第 1 页时写进输入串 "-"
  -- 1 字符，退格一次即可删除。
  if context:has_menu() and key_repr == "equal" then
    return 2
  end

  if key_repr == "minus" and (context:has_menu() or context:is_composing()) then
    if context:has_menu() then
      local segment = context.composition:back()
      local page_size = get_page_size(env)
      local page_start = math.floor(segment.selected_index / page_size) * page_size
      if page_start > 0 then return 2 end        -- 已翻页 -> 上一页
    end
    -- 写进输入串显示 "-"，不直接上屏。
    local input = context.input or ""
    local raw = input .. env.tail
    local position = env.tail_cursor > 0 and (#input + env.tail_cursor)
        or math.max(0, math.min(context.caret_pos or #input, #input))
    env.edit_raw(insert_at(raw, position, "-"), position + 1)
    return 1
  end
  if mixed and key_repr == "Escape" then
    env.clear_virtual_state(); context:clear(); return 1
  end
  if env.prefix_cursor ~= nil then
    local raw = env.raw_buffer .. (context.input or "") .. env.tail
    local pos = env.prefix_cursor
    local value = keypad_literals[key_repr] or (key_repr ~= "apostrophe" and key_repr ~= "slash" and env.punctuation(key_repr)) or
        (is_letter_or_apostrophe(key_repr) and letter_value(key_repr))
    local handled = true
    if value then raw = insert_at(raw, pos, value); pos = pos + #value
    elseif key_repr == "BackSpace" then
      if pos > 0 then pos = prev_pos(raw, pos); raw = erase_at(raw, pos) end
    elseif key_repr == "Delete" then
      if pos < #raw then raw = erase_at(raw, pos) end
    elseif key_repr == "Left" then pos = prev_pos(raw, pos)
    elseif key_repr == "Right" then pos = next_pos(raw, pos)
    elseif key_repr == "Home" then pos = 0
    elseif key_repr == "End" then pos = #raw
    else handled = false end
    if handled then
      env.buffer, env.raw_buffer, env.selections = "", "", {}
      env.edit_raw(raw, pos)
      return 1
    end
  end
  if env.buffer ~= "" then
    local pos = env.tail_cursor > 0 and #(context.input or "") + env.tail_cursor
        or context.caret_pos or #(context.input or "")
    if key_repr == "Home" or ((key_repr == "Left" or key_repr == "BackSpace") and pos == 0) then
      local restored = key_repr == "Home" and 0 or #env.raw_buffer
      env.reopen_prefix(restored)
      if key_repr == "BackSpace" and restored > 0 then
        local raw = (context.input or "") .. env.tail
        local previous = prev_pos(raw, restored)
        env.edit_raw(erase_at(raw, previous), previous)
      end
      return 1
    end
  end
  local keypad_value = keypad_literals[key_repr]
  if (key_repr == "Return" or key_repr == "KP_Enter") and mixed then
    local output = env.raw_buffer .. (context.input or "") .. env.tail
    env.clear_virtual_state()
    context:clear()
    if output ~= "" then env.engine:commit_text(output) end
    return 1
  end
  if context:is_composing() then
    keypad_value = keypad_value or (key_repr ~= "apostrophe" and key_repr ~= "slash" and env.punctuation(key_repr))
  end

  -- Keep the top-row candidate keys as the only numbered candidate selector.
  -- When a keypad-tail composition is active, handle that selection before
  -- Rime's ordinary selector can commit it to the application. Read the
  -- candidate directly and append it to the virtual input-bar buffer.
  if not env.literal_only and context:has_menu() and (env.tail ~= "" or env.buffer ~= "") then
    local top_row_index = {
      ["1"] = 0, ["2"] = 1, ["3"] = 2, ["4"] = 3, ["5"] = 4,
      ["6"] = 5, ["7"] = 6, ["8"] = 7, ["9"] = 8, ["0"] = 9,
    }
    local index = top_row_index[key_repr]
    if index ~= nil then
      -- Context:select emits select_notifier and can immediately commit via
      -- Rime's editor. Read the candidate without firing that notifier.
      local segment = context.composition:back()
      local page_size = get_page_size(env)
      local page_start = math.floor(segment.selected_index / page_size) * page_size
      local candidate = index < page_size and segment:get_candidate_at(page_start + index)
      if candidate and env.accept_current_candidate(candidate) then
        return 1
      end
      return 1
    end
    if key_repr == "space" and
        env.accept_current_candidate() then
      return 1
    end
  end

  if env.literal_only and key_repr == "space" then
    local output = context.input or ""
    env.clear_virtual_state(); context:clear()
    if output ~= "" then env.engine:commit_text(output) end
    return 1
  end
  if mixed and context:is_composing() then
    local input = context.input or ""
    local raw = input .. env.tail
    local position = env.tail_cursor > 0 and (#input + env.tail_cursor) or
        math.max(0, math.min(context.caret_pos or #input, #input))
    -- 普通拼音使用本次已映射的符号，成对引号每个按键只切换一次。
    if (calc_mode or not env.dynamic_symbols) and punctuation_value(key_repr) then
      keypad_value = env.punctuation(key_repr)
    end
    local value = keypad_value or
        (is_letter_or_apostrophe(key_repr) and letter_value(key_repr))
    if value then
      env.edit_raw(insert_at(raw, position, value), position + #value)
      return 1
    end
    if key_repr == "BackSpace" then
      if position > 0 then
        local previous = prev_pos(raw, position)
        env.edit_raw(erase_at(raw, previous), previous)
      end
      return 1
    end
    if key_repr == "Delete" then
      if position < #raw then env.edit_raw(erase_at(raw, position), position) end
      return 1
    end
    if key_repr == "Left" then
      env.move_cursor(prev_pos(raw, position))
      return 1
    end
    if key_repr == "Right" then
      env.move_cursor(next_pos(raw, position))
      return 1
    end
    if key_repr == "Home" then
      env.move_cursor(0)
      return 1
    end
    if key_repr == "End" then
      env.move_cursor(#raw)
      return 1
    end
  end

  if not keypad_value then
    return 2
  end

  -- Rime 原生流水线在没有拼音组合时不会把 KP_0…KP_9 这类小键盘键符号翻译成
  -- 普通数字与运算符，return 2 会让它们在很多 TSF 宿主里直接消失。所以自己提交，
  -- 让小键盘在候选序列之外也能用。
  --
  -- 这里天然就是“模式决定标点”：进入本函数时英文模式已提前交还宿主，走到这里
  -- 一定是中文模式，keypad_value 里的 "/" "*" "-" "+" "." 本身就是 ASCII 运算符
  -- 与小数点，正是中文模式下小键盘该有的样子（KP_Decimal 因此仍能打出 4.5）。
  if not context:is_composing() then
    env.clear_virtual_state()
    env.engine:commit_text(keypad_value)
    remember_commit(env, keypad_value)
    return 1
  end

  -- Split the current input at its actual Rime caret.  The keypad number is
  -- rendered exactly at that insertion point; the caret then advances into
  -- the virtual tail and later letters follow it there.
  local input = context.input or ""
  local caret = math.max(0, math.min(context.caret_pos or #input, #input))
  local before = input:sub(1, caret)
  local after = input:sub(caret + 1)
  if before == "" then
    env.edit_raw(keypad_value .. after, #keypad_value)
    return 1
  end

  -- 按键到这里已经生成了字面字符。普通拼音组合中的符号参与拼写。
  if keypad_value:match("^%d$") or (env.dynamic_symbols and not calc_mode) then
    env.edit_raw(before .. keypad_value .. after, caret + #keypad_value)
    return 1
  end

  env.tail = keypad_value .. after
  env.tail_cursor = #keypad_value
  env.replace_active_input(before)
  env.publish_tail()
  return 1
end

function keypad_input.fini(env)
  if env.update_connection then
    env.update_connection:disconnect()
  end
end

-- The auxiliary filter and its selection notifier share the trigger pattern.
-- Suspend that trigger only while the keypad processor owns a literal copy.
local literal_search = {}
function literal_search.init(env)
  env.search_filter = require("search")
  env.search_filter.init(env)
  local original_key = env.search_key_alt
  local context = env.engine.context
  local function refresh(ctx)
    env.literal_search_active = ctx:get_property(literal_search_property) == "1"
    env.search_key_alt = env.literal_search_active and "%z" or original_key
  end
  refresh(context)
  env.literal_search_connection = context.property_update_notifier:connect(function(ctx, property)
    if property == literal_search_property then refresh(ctx) end
  end)
end

function literal_search.func(input, env)
  if env.literal_search_active then
    for cand in input:iter() do yield(cand) end
    return
  end
  env.search_filter.func(input, env)
end

function literal_search.tags_match(segment, env)
  return env.search_filter.tags_match(segment, env)
end

function literal_search.fini(env)
  env.literal_search_connection:disconnect()
  env.search_filter.fini(env)
end

keypad_input.literal_search = literal_search

return keypad_input
