-- Local candidate preferences. Only materialize a bounded prefix when a code has rules.
local function filter(input, env)
    local code = env.engine.context.input
    if code == "" then
        for candidate in input:iter() do yield(candidate) end
        return
    end
    local file = io.open(env.path, "r")
    local rules, waiting = {}, {}
    if file then
        for line in file:lines() do
            local key, text, weight, pin, mode = line:match("^([^\t]+)\t([^\t]+)\t(%-?%d+)\t(%d+)\t?([^\r\n]*)$")
            -- Older menus used -1000 as a permanent exclusion. Treat those
            -- rows as eligible for learning too, including through other codes.
            local reset = weight == "-1000" or mode == "relearn"
            if reset then waiting[#waiting + 1] = text end
            if key == code then
                rules[text] = {weight = tonumber(weight), pin = tonumber(pin), reset = reset}
            end
        end
        file:close()
    end
    local words = #waiting > 0 and ("\t" .. table.concat(waiting, "\t") .. "\t") or ""
    if words ~= env.waiting then
        env.engine.context:set_property("hanlin_waiting", words)
        env.waiting = words
    end
    if next(rules) == nil then
        for candidate in input:iter() do yield(candidate) end
        return
    end

    local prefix, fixed, order = {}, {}, 0
    local function flush()
        table.sort(prefix, function(a, b)
            return a.rank < b.rank or (a.rank == b.rank and a.order < b.order)
        end)
        local index, slot = 1, 1
        while index <= #prefix or next(fixed) do
            local item = fixed[slot]
            if item then
                yield(item)
                fixed[slot] = nil
            elseif index <= #prefix then
                yield(prefix[index].candidate)
                index = index + 1
            end
            slot = slot + 1
        end
    end
    for candidate in input:iter() do
        order = order + 1
        if order == 257 then flush() end
        local rule = rules[candidate.text]
        if not rule or not rule.reset then
            if order > 256 then
                yield(candidate)
            elseif rule and rule.pin > 0 and rule.pin <= 9 and not fixed[rule.pin] then
                fixed[rule.pin] = candidate
            else
                prefix[#prefix + 1] = {candidate = candidate, order = order, rank = order - (rule and rule.weight or 0)}
            end
        end
    end
    if order <= 256 then flush() end
end

return {
    P = function(key, env)
        if key.keycode ~= 0xffe0 or not key:ctrl() then return 2 end
        env.engine.context:refresh_non_confirmed_composition()
        return 1
    end,
    F = {
        init = function(env) env.path = rime_api.get_user_data_dir() .. "/hanlin_candidate_rules.tsv" end,
        func = filter,
    },
}
