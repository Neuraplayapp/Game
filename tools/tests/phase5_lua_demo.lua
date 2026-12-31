-- L10a demo script: quest/gate logic on the engine without a C++ rebuild.
world.log('boot')
local wall = world.object('stone_wall')
assert(wall > 0, 'stone_wall lookup failed')
local x, y, z = world.position(wall)
world.log(string.format('wall id=%d at %.2f %.2f %.2f', wall, x, y, z))

-- Enter/leave trigger around the camera start position.
world.trigger{name='gate', shape='box', min={-2, -2, 2}, max={2, 4, 8},
  on_enter=function(c) world.log('enter:'..c.object..'@'..c.name) end,
  on_leave=function(c) world.log('leave:'..c.object..'@'..c.name) end}

-- Break trigger over the wall: celebrate through the editor command bridge.
world.trigger{name='wall', shape='box', min={-4, 0, -4}, max={4, 4, 4},
  on_break=function(c)
    world.log('break:'..c.object..'@'..c.name)
    local ok, err = world.command('toggle_snap')
    assert(ok, err)
    world.log('command:ok')
  end}

-- Noise trigger around the wall: a hit that does not break is noise.
world.trigger{name='noise_zone', shape='sphere', center={0, 1.5, 0}, radius=6,
  on_noise=function(c) world.log('noise:'..c.object..'@'..c.name) end}

-- Fire trigger around the camera: the ignite hook reports burn events here.
world.trigger{name='burn_zone', shape='box', min={-2, -2, 2}, max={2, 5, 8},
  on_burn=function(c) world.log('burn:'..c.object..'@'..c.name) end}
