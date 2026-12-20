local M = {}

local function root(buffer)
  return vim.fs.root(buffer, "blit.project") or vim.fs.root(buffer, { "publish.json", ".git" })
    or vim.fs.dirname(vim.api.nvim_buf_get_name(buffer))
    or vim.fn.getcwd()
end

function M.setup(options)
  options = options or {}
  vim.filetype.add({ extension = { bl = "blit" } })

  local server = options.language_server or "blitls"
  local function attach(buffer)
    if vim.fn.executable(server) == 1 then
      vim.lsp.start({
        name = "blitls",
        cmd = { server, "--stdio" },
        root_dir = root(buffer),
        init_options = { blueprintDocuments = true },
      }, { bufnr = buffer })
    end
  end

  local group = vim.api.nvim_create_augroup("BlitLanguageServer", { clear = true })
  vim.api.nvim_create_autocmd("BufReadCmd", {
    group = group,
    pattern = "blit-blueprint://*",
    callback = function(event)
      local uri = vim.api.nvim_buf_get_name(event.buf)
      local file = vim.fs.normalize(vim.uri_to_fname((uri:gsub("^blit%-blueprint:", "file:")))):gsub("\\", "/")
      local owner
      for _, client in ipairs(vim.lsp.get_clients({ name = "blitls" })) do
        local directory = client.config.root_dir
        local prefix = directory and (vim.fs.normalize(directory):gsub("\\", "/"):gsub("/+$", "") .. "/")
        if prefix and vim.startswith(file, prefix)
          and (not owner or #directory > #owner.config.root_dir) then
          owner = client
        end
      end
      local reply = owner and owner:request_sync("blit/blueprintContents", { uri = uri }, 2000)
      local contents = reply and reply.result
      if type(contents) ~= "string" then
        contents = reply and reply.err and reply.err.message or "Blueprint contents are unavailable"
      end
      vim.bo[event.buf].buftype = "nofile"
      vim.bo[event.buf].modifiable = true
      vim.api.nvim_buf_set_lines(event.buf, 0, -1, false, vim.split(contents, "\n", { plain = true }))
      vim.bo[event.buf].modified = false
      vim.bo[event.buf].modifiable = false
    end,
  })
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
  if has_dap then
    dap.adapters.blit = {
      type = "executable",
      command = options.debugger or "blitdbg",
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
