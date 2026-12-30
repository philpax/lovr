--!strict
--!native
-- A module that asks for native code at load.
return function(values: { number }): number
  local total = 0
  for _, value in values do
    total += value
  end
  return total
end
