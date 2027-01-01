local M = {}

local function root(buffer)
  return vim.fs.root(buffer, "blit.project") or vim.fs.root(buffer, { "publish.json", ".git" })
    or vim.fs.dirname(vim.api.nvim_buf_get_name(buffer))
    or vim.fn.getcwd()
end

function M.setup(options)
  options = options or {}
  vim.filetype.add({ extension = { bl = "blit" } })

  local server, debugger
  if #vim.api.nvim_get_runtime_file("autoload/blit.vim", false) > 0 then
    server = vim.fn["blit#Server"](options.language_server or "")
    debugger = options.debugger or vim.fn["blit#Companion"](server, "blitdbg")
  else
    -- Preserve standalone Lua configurations without the Vim runtime files.
    server = vim.fn.resolve(vim.fn.exepath(options.language_server or "blitls"))
    debugger = options.debugger or (server ~= "" and vim.fn.exepath(vim.fs.dirname(server) .. "/blitdbg") or "")
  end
  local function attach(buffer)
    vim.b[buffer].blit_language_server = server
    if server == "" then
      vim.notify_once("Blit: cannot find blitls. Check your SDK or set language_server in setup().",
        vim.log.levels.WARN)
    else
      vim.lsp.start({
        name = "blitls",
        cmd = { server, "--stdio" },
        root_dir = root(buffer),
      }, { bufnr = buffer })
    end
  end

  local group = vim.api.nvim_create_augroup("BlitLanguageServer", { clear = true })
  vim.api.nvim_create_autocmd("FileType", {
    group = group,
    pattern = "blit",
    callback = function(event)
      attach(event.buf)
    end,
  })
  for _, buffer in ipairs(vim.api.nvim_list_bufs()) do
    if vim.api.nvim_buf_is_loaded(buffer) and vim.bo[buffer].filetype == "blit" then
      attach(buffer)
    end
  end

  local has_dap, dap = pcall(require, "dap")
  if has_dap and debugger ~= "" then
    dap.adapters.blit = {
      type = "executable",
      command = debugger,
      args = { "--stdio" },
      options = { detached = false },
    }
    dap.configurations.blit = {
      {
        name = "Debug current Blit script",
        type = "blit",
        request = "launch",
        program = function()
          return vim.api.nvim_buf_get_name(0)
        end,
        cwd = function()
          return root(0)
        end,
      },
    }
  end
end

return M
