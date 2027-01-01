local function run()
  local repo = assert(vim.env.BLIT_EDITOR_REPO)
  local sdk = assert(vim.env.BLIT_EDITOR_SDK)
  vim.opt.runtimepath:prepend(repo .. "/editors/vim")
  vim.opt.runtimepath:prepend(repo .. "/editors/neovim")
  vim.opt.runtimepath:prepend(assert(vim.env.BLIT_NVIM_DAP))
  vim.cmd("filetype plugin on")
  vim.cmd("runtime ftdetect/blit.vim")
  require("blit").setup()
  vim.cmd("edit main.bl")
  assert(vim.bo.filetype == "blit")
  assert(vim.wait(5000, function()
    return #vim.lsp.get_clients({ bufnr = 0 }) > 0
  end, 30), "Blit LSP did not attach")

  local client = assert(vim.lsp.get_clients({ bufnr = 0, name = "blitls" })[1])
  assert(client.root_dir == vim.fn.getcwd(), client.root_dir)
  assert(client.config.cmd[1] == vim.fn.resolve(sdk .. "/blitls"))
  local function query(method, line, character, extra)
    local params = extra or {}
    params.textDocument = { uri = vim.uri_from_bufnr(0) }
    if not params.range then params.position = { line = line, character = character } end
    local reply = assert(client:request_sync("textDocument/" .. method, params, 5000, vim.api.nvim_get_current_buf()))
    assert(not reply.err and reply.result, vim.inspect(reply))
    return reply.result
  end
  local function completion(row, col, name)
    local items = query("completion", row, col)
    for _, item in ipairs(items.items or items) do
      if item.label == name then return end
    end
    error("missing completion " .. name)
  end
  assert(query("definition", 1, 16).uri:match("/library.bl$"))
  assert(query("hover", 1, 16).contents.value:match("score"))
  assert(query("signatureHelp", 1, 21).signatures[1].parameters[1].label == "points")
  assert(#query("references", 1, 16, { context = { includeDeclaration = true } }) >= 2)
  completion(1, 15, "score")
  completion(2, 9, "value")

  local original = vim.api.nvim_buf_get_lines(0, 0, -1, false)
  local function replace(lines)
    vim.api.nvim_buf_set_lines(0, 0, -1, false, lines)
  end
  local partial = { "fn broken(", "unrelated := 3", 'print("hello")' }
  replace(partial)
  vim.cmd("normal! gggqG")
  assert(vim.deep_equal(vim.api.nvim_buf_get_lines(0, 0, -1, false), partial))

  local damaged = { "fn work(pos : vec2)", "    if true then" }
  for _ = 1, 125 do
    vim.list_extend(damaged, { "    print(unknown)", "    print(1))" })
  end
  vim.list_extend(damaged, { "    point := pos", "    print(point.x)", "    math.floor()" })
  replace(damaged)
  assert(vim.wait(5000, function() return #vim.diagnostic.get(0) > 0 end), "missing diagnostic")
  local row = #damaged - 2
  completion(row, 16, "x")
  assert(query("definition", row, 11).range.start.line == row - 1)
  assert(query("hover", row, 11).contents.value:match("vec2"))
  local cursor = { line = row + 1, character = 15 }
  local fixes = query("codeAction", row + 1, 15, {
    range = { start = cursor, ["end"] = cursor }, context = { diagnostics = {} },
  })
  assert(fixes[1] and fixes[1].title == "Import math", vim.inspect(fixes))
  vim.lsp.util.apply_workspace_edit(fixes[1].edit, client.offset_encoding)
  assert(vim.fn.getline(1) == "import math" and vim.fn.getline(2) == damaged[1])
  replace({ "value:=1" })
  vim.lsp.buf.format({ async = false })
  assert(vim.fn.getline(1) == "value := 1")
  replace(original)
  assert(vim.wait(5000, function() return #vim.diagnostic.get(0) == 0 end), "stale diagnostic")
  vim.bo.modified = false

  local dap = require("dap")
  assert(dap.adapters.blit.command == vim.fn.resolve(sdk .. "/blitdbg"))
  local stopped, terminated, output, failure = false, false, {}, nil
  dap.listeners.after.event_stopped.blit_test = function(session, event)
    stopped = event.reason == "entry"
    vim.schedule(function()
      session:request("stackTrace", {threadId = event.threadId}, function(err, reply)
        if err or not reply or not reply.stackFrames[1] then
          failure = vim.inspect(err or reply)
          return
        end
        dap.continue()
      end)
    end)
  end
  dap.listeners.after.event_output.blit_test = function(_, body)
    if body.category == "stdout" then
      output[#output + 1] = body.output
    end
  end
  dap.listeners.after.event_terminated.blit_test = function()
    terminated = true
  end
  local configuration = vim.deepcopy(dap.configurations.blit[1])
  configuration.stopOnEntry = true
  dap.run(configuration)
  assert(vim.wait(8000, function()
    return terminated or failure
  end, 30), "Blit DAP did not complete")
  assert(not failure, failure)
  assert(stopped and table.concat(output) == "10\n", vim.inspect(output))
  print("Blit Neovim language and debugger integration verified")
end

local success, error = pcall(run)
if not success then
  vim.api.nvim_err_writeln(tostring(error))
  vim.cmd("cquit 1")
end
vim.cmd("qa!")
