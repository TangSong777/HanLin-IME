-- One index per profile, shared by the Lua filters in all input sessions.
-- Older hosts and the offline preview omit the revision and read on demand.
local cached
local function load_rules(path, revision)
    local previous = cached and cached.path == path and cached
    if previous and revision ~= "" and revision == previous.revision then
        return previous
    end
    local index = {path = path, revision = revision, codes = {}, waiting = ""}
    if revision ~= "missing" then
        local file = io.open(path, "r")
        if not file then
            if revision ~= "" and previous then return previous end
            return index
        end
        local waiting = {}
        for line in file:lines() do
            local code, text, weight, pin, mode = line:match("^([^\t]+)\t([^\t]+)\t(%-?%d+)\t(%d+)\t?([^\r\n]*)$")
            if code then
                -- Older releases represented a reset with weight -1000.
                local reset = weight == "-1000" or mode == "relearn"
                if reset then waiting[#waiting + 1] = text end
                local rules = index.codes[code] or {}
                rules[text] = {weight = tonumber(weight), pin = tonumber(pin), reset = reset}
                index.codes[code] = rules
            end
        end
        file:close()
        if #waiting > 0 then index.waiting = "\t" .. table.concat(waiting, "\t") .. "\t" end
    end
    cached = index
    return index
end

local function filter(input, env)
    local context = env.engine.context
    local code = context.input
    local rules
    if code ~= "" then
        local index = load_rules(env.path, context:get_property("hanlin_rules_revision") or "")
        if index.waiting ~= env.waiting then
            context:set_property("hanlin_waiting", index.waiting)
            env.waiting = index.waiting
        end
        rules = index.codes[code]
    end
    if not rules then
        for candidate in input:iter() do yield(candidate) end
        return
    end

    -- Only an unseen word can still jump ahead. Keep this state local to the
    -- stream: several input sessions can be reading the same profile index.
    local boosts, fixed, ranked = {}, {}, false
    for _, rule in pairs(rules) do
        if not rule.reset then
            if rule.weight > 0 then boosts[#boosts + 1] = rule end
            if rule.weight ~= 0 then ranked = true end
            if rule.pin >= 1 and rule.pin <= 9 then fixed[rule.pin] = false end
        end
    end
    if not ranked and not next(fixed) then
        for candidate in input:iter() do
            local rule = rules[candidate.text]
            if not rule or not rule.reset then yield(candidate) end
        end
        return
    end
    table.sort(boosts, function(a, b) return a.weight < b.weight end)
    local matched, max_boost = {}, boosts[#boosts] and boosts[#boosts].weight or 0
    local pending, order, slot = {}, 0, 1
    local function emit(final)
        while #pending > 0 or next(fixed) do
            local pin = fixed[slot]
            if pin then
                yield(pin)
            elseif pin == false and not final then
                return
            elseif #pending > 0 then
                local item = pending[1]
                if not final and item.rank > order + 1 - max_boost then return end
                yield(item.candidate)
                table.remove(pending, 1)
            elseif not final then
                return
            end
            fixed[slot] = nil
            slot = slot + 1
        end
    end
    for candidate in input:iter() do
        order = order + 1
        local rule = rules[candidate.text]
        -- The upstream uniquifier only sees words already sent to the menu.
        -- A boosted word may still be buffered while another reading arrives.
        if not rule or (not rule.reset and not matched[rule]) then
            if rule and rule.weight > 0 then
                matched[rule] = true
                while #boosts > 0 and matched[boosts[#boosts]] do
                    boosts[#boosts] = nil
                end
                max_boost = boosts[#boosts] and boosts[#boosts].weight or 0
            end
            if order > 256 then
                yield(candidate)
            elseif rule and fixed[rule.pin] == false then
                fixed[rule.pin] = candidate
            else
                local rank = order - (rule and rule.weight or 0)
                local at = #pending + 1
                while at > 1 and pending[at - 1].rank > rank do at = at - 1 end
                table.insert(pending, at, {candidate = candidate, rank = rank})
            end
        end
        if order <= 256 then emit(order == 256) end
    end
    if order < 256 then emit(true) end
end

return {
    P = function(key, env)
        if key.keycode ~= 0xffe0 or not key:ctrl() then return 2 end
        cached = nil
        env.engine.context:refresh_non_confirmed_composition()
        return 1
    end,
    F = {
        init = function(env) env.path = rime_api.get_user_data_dir() .. "/hanlin_candidate_rules.tsv" end,
        func = filter,
    },
}
