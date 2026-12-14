local function run()
  local repo = assert(vim.env.BLIT_EDITOR_REPO)
  local sdk = assert(vim.env.BLIT_EDITOR_SDK)
  vim.opt.runtimepath:prepend(repo .. "/editors/vim")
  vim.opt.runtimepath:prepend(repo .. "/editors/neovim")
  vim.opt.runtimepath:prepend(assert(vim.env.BLIT_NVIM_DAP))
  vim.cmd("filetype plugin on")
  vim.cmd("runtime ftdetect/blit.vim")
  require("blit").setup({
    language_server = sdk .. "/blitls",
    debugger = sdk .. "/blitdbg",
  })
  vim.cmd("edit main.bl")
  assert(vim.bo.filetype == "blit")
  assert(vim.wait(5000, function()
    return #vim.lsp.get_clients({ bufnr = 0 }) > 0
  end, 30), "Blit LSP did not attach")
  local result = vim.lsp.buf_request_sync(0, "textDocument/definition", {
    textDocument = { uri = vim.uri_from_bufnr(0) },
    position = { line = 1, character = 16 },
  }, 5000)
  local _, response = next(assert(result))
  assert(response and response.result and response.result.uri:match("/library.bl$"), vim.inspect(result))

  local dap = require("dap")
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
