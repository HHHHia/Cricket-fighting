# 内容校验器（纯 PowerShell，不依赖 Python / Node）
#
#   .\tools\validate_content.ps1
#   .\tools\validate_content.ps1 -ContentRoot .\content
#
# 退出码：0 全部通过（可以有 warning），1 有 error，2 路径不对。

[CmdletBinding()]
param([string]$ContentRoot = '')

$ErrorActionPreference = 'Stop'

if (-not $ContentRoot) { $ContentRoot = Join-Path $PSScriptRoot '..\content' }
if (-not (Test-Path $ContentRoot)) {
    Write-Host "[fatal] content root not found: $ContentRoot" -ForegroundColor Red
    exit 2
}
$Root = (Resolve-Path $ContentRoot).Path

$script:Errors = 0
$script:Warns = 0

function Fail([string]$src, [string]$msg) {
    $script:Errors++
    Write-Host ("[error] {0}: {1}" -f $src, $msg) -ForegroundColor Red
}
function Warn([string]$src, [string]$msg) {
    $script:Warns++
    Write-Host ("[warn ] {0}: {1}" -f $src, $msg) -ForegroundColor Yellow
}
function Pass([string]$msg) {
    Write-Host ("[ok   ] {0}" -f $msg) -ForegroundColor Green
}

function Read-Json([string]$path, [string]$src) {
    try {
        return (Get-Content -Raw -Encoding UTF8 $path | ConvertFrom-Json)
    } catch {
        Fail $src ("JSON 解析失败: " + $_.Exception.Message)
        return $null
    }
}

function Prop($obj, [string]$name) {
    if ($null -eq $obj) { return $null }
    $p = $obj.PSObject.Properties[$name]
    if ($null -eq $p) { return $null }
    return $p.Value
}

function ArrOf($obj, [string]$name) {
    $v = Prop $obj $name
    if ($null -eq $v) { return @() }
    return @($v)
}

function Need($obj, [string]$name, [string]$src) {
    # 只看字段在不在：空数组（"skills": []）经管道回来会变成 $null，按值判断会误报
    if ($null -eq $obj -or $null -eq $obj.PSObject.Properties[$name]) {
        Fail $src ("缺少必填字段 '{0}'" -f $name)
        return $false
    }
    return $true
}

function InRange($obj, [string]$name, [double]$lo, [double]$hi, [string]$src) {
    $v = Prop $obj $name
    if ($null -eq $v) { return }
    if ([double]$v -lt $lo -or [double]$v -gt $hi) {
        Fail $src ("{0}={1} 超出范围 [{2}, {3}]" -f $name, $v, $lo, $hi)
    }
}

function CheckColor($obj, [string]$name, [string]$src) {
    $v = Prop $obj $name
    if ($null -eq $v) { return }
    if (@($v).Count -ne 4) {
        Fail $src ("{0} 必须是 4 个 0-255 的整数" -f $name)
        return
    }
    foreach ($c in $v) {
        if ([int]$c -lt 0 -or [int]$c -gt 255) {
            Fail $src ("{0} 分量 {1} 超出 0-255" -f $name, $c)
            return
        }
    }
}

# ---------------------------------------------------------------------------
$SkillKinds = @('cooldown', 'on_hit', 'on_hit_by', 'on_low_hp', 'on_wall_bounce', 'manual', 'passive')
$SkillOps = @('add_speed', 'shield', 'lifesteal', 'slow_field', 'teleport', 'resize', 'bounce_boost', 'heal', 'pierce')
$VfxTypes = @('trail', 'burst', 'ring', 'flash', 'screen_shake', 'hit_stop')
$VfxOns = @('cast', 'hit', 'expire')
# 地图随机事件（ADR-023）：kind 决定用哪些字段，op 复用技能那套修饰器
$HazardKinds = @('zone_damage', 'zone_slow', 'portal', 'pickup', 'launcher', 'spike')
$HazardOps = @('add_speed', 'shield', 'lifesteal', 'slow_field', 'teleport', 'resize', 'bounce_boost', 'heal', 'pierce', 'cooldown_reset')

# 随机事件模板的字段检查：地图的 hazards 与 content/hazards/default.json 共用一套，
# 免得两处规则漂移。$checkCount 只在检查地图时限制条数（默认表不受 8 条限制）。
function CheckHazards([string]$src, $list, [bool]$checkCount) {
    if ($null -eq $list) { return }
    if ($checkCount -and @($list).Count -gt 8) {
        Fail $src ("hazards 最多 8 个，当前 " + @($list).Count)
    }
    foreach ($h in $list) {
        if ($null -eq $h) { continue }
        $kind = Prop $h 'kind'
        if ($HazardKinds -notcontains $kind) {
            Fail $src ("hazards[].kind='{0}' 不合法" -f $kind)
            continue
        }
        InRange $h 'firstAt' 0 600 $src
        InRange $h 'interval' 0 120 $src
        InRange $h 'maxAlive' 1 8 $src
        InRange $h 'warnTime' 0.1 8 $src
        InRange $h 'activeTime' 0.2 30 $src
        InRange $h 'radius' 20 600 $src
        InRange $h 'value' 0 5000 $src
        InRange $h 'factor' 0.0 1.0 $src
        InRange $h 'pairDist' 50 3000 $src
        InRange $h 'minPlayerDist' 0 1000 $src
        InRange $h 'portalGuard' 0 10 $src
        InRange $h 'angle' -360 360 $src
        InRange $h 'speed' 50 1800 $src
        InRange $h 'push' 0 1800 $src
        InRange $h 'length' 20 600 $src

        if ($kind -eq 'zone_damage' -and [double](Prop $h 'value') -le 0) {
            Fail $src "zone_damage 的 value（砸中一次的伤害）必须大于 0"
        }
        if ($kind -eq 'zone_slow') {
            $f = [double](Prop $h 'factor')
            if ($f -le 0 -or $f -ge 1) {
                Fail $src "zone_slow 的 factor 必须在 (0,1) 之间（0 会粘死，1 等于没减速）"
            }
        }
        if ($kind -eq 'pickup') {
            if ($HazardOps -notcontains (Prop $h 'op')) {
                Fail $src ("hazards[].op='{0}' 不合法" -f (Prop $h 'op'))
            }
            if ([double](Prop $h 'value') -lt 0) {
                Fail $src "pickup 的 value 不能是负数"
            }
            if ((Prop $h 'op') -eq 'bounce_boost' -and [double](Prop $h 'duration') -le 0) {
                Fail $src "bounce_boost 的 duration 必须大于 0（否则糖一吃就没）"
            }
        }
        if ($kind -eq 'portal') {
            $pairDist = [double](Prop $h 'pairDist')
            $radius = [double](Prop $h 'radius')
            if ($pairDist -lt $radius * 2) {
                Fail $src "portal 的 pairDist 必须 ≥ 2 倍 radius（两个门不能叠在一起）"
            }
        }
        if ($kind -eq 'launcher') {
            if ([double](Prop $h 'speed') -le 0) {
                Fail $src "launcher 的 speed 必须大于 0（不然板子弹不动）"
            }
            if ([double](Prop $h 'radius') -gt 120) {
                Fail $src "launcher 的 radius 不应超过 120（太大等于半张图都是板子）"
            }
        }
        if ($kind -eq 'spike') {
            if ([double](Prop $h 'value') -le 0) {
                Fail $src "spike 的 value（扎一次的伤害）必须大于 0"
            }
            if ([double](Prop $h 'radius') -gt 80) {
                Fail $src "spike 的 radius 不应超过 80（地刺贴墙，太大会变成整面墙都是刺）"
            }
        }
    }
}

$SkillDir = Join-Path $Root 'skills'
$CharDir = Join-Path $Root 'characters'
$MapDir = Join-Path $Root 'maps'

$SkillIds = @{}
$SkillTriggerKinds = @{}
$SkillCount = 0
$CharCount = 0
$MapCount = 0

# ---- skills --------------------------------------------------------------
if (Test-Path $SkillDir) {
    Get-ChildItem $SkillDir -Filter *.json | Sort-Object Name | ForEach-Object {
        $src = "skills/" + $_.BaseName
        $d = Read-Json $_.FullName $src
        if ($null -eq $d) { return }

        $id = Prop $d 'id'
        if ($null -eq $id) { Fail $src "缺少 id"; return }
        if ($id -ne $_.BaseName) { Fail $src ("id='{0}' 与文件名不一致" -f $id) }
        if ($SkillIds.ContainsKey($id)) { Fail $src ("技能 id 重复: " + $id) }
        $SkillIds[$id] = $true

        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }
        if (-not (Need $d 'name' $src)) { }
        $name = Prop $d 'name'
        if ($null -ne $name -and -not (Prop $name 'en')) { Fail $src "name.en 不能为空" }

        $trigger = Prop $d 'trigger'
        if (-not (Need $d 'trigger' $src)) { }
        if ($null -ne $trigger) {
            $kind = Prop $trigger 'kind'
            if ($SkillKinds -notcontains $kind) { Fail $src ("trigger.kind='{0}' 不合法" -f $kind) }
            else { $SkillTriggerKinds[$id] = $kind }
            InRange $trigger 'cooldown' 0.5 60 $src
            InRange $trigger 'hpBelow' 0.0 1.0 $src
        }

        $charge = Prop $d 'charge'
        if ($null -ne $charge) {
            InRange $charge 'duration' 0.2 10 $src
            InRange $charge 'durationMin' 0.0 10 $src
            InRange $charge 'durationLearningCasts' 1 50 $src
            InRange $charge 'interruptImmuneCasts' 0 100 $src
            InRange $charge 'releaseSpeed' 50 2000 $src
            InRange $charge 'aimLag' 0.0 2.0 $src
            InRange $charge 'aimJitterDeg' 0.0 45 $src
            InRange $charge 'aimLagMin' 0.0 2.0 $src
            InRange $charge 'aimJitterMinDeg' 0.0 45 $src
            InRange $charge 'aimLearningCasts' 1 50 $src
            InRange $charge 'ramDamageScale' 0.0 5.0 $src
            InRange $charge 'turnSpeed' 30 1440 $src
            $durMin = Prop $charge 'durationMin'
            $durMax = Prop $charge 'duration'
            if ($null -ne $durMin -and $null -ne $durMax -and [double]$durMin -gt [double]$durMax) {
                Fail $src "durationMin 不能大于 duration（否则越放越慢）"
            }
            $lagMin = Prop $charge 'aimLagMin'
            $lagMax = Prop $charge 'aimLag'
            if ($null -ne $lagMin -and $null -ne $lagMax -and [double]$lagMin -gt [double]$lagMax) {
                Fail $src "aimLagMin 不能大于 aimLag（否则越放越不准）"
            }
            $jitMin = Prop $charge 'aimJitterMinDeg'
            $jitMax = Prop $charge 'aimJitterDeg'
            if ($null -ne $jitMin -and $null -ne $jitMax -and [double]$jitMin -gt [double]$jitMax) {
                Fail $src "aimJitterMinDeg 不能大于 aimJitterDeg（否则越放越不准）"
            }
        }

        # 蓄力技能靠 charge 生效，引力/大招技能靠 gravity / omnipull，铺痕技能靠 trail，
        # 火雨靠 meteor，环绕小球靠 orbit，都可以没有 modifiers
        $mods = ArrOf $d 'modifiers'
        $gravity = Prop $d 'gravity'
        $omnipull = Prop $d 'omnipull'
        $trail = Prop $d 'trail'
        $burst = Prop $d 'burst'
        $meteor = Prop $d 'meteor'
        $orbit = Prop $d 'orbit'
        if ($mods.Count -eq 0 -and $null -eq $charge -and $null -eq $gravity -and $null -eq $omnipull -and $null -eq $trail -and $null -eq $burst -and $null -eq $meteor -and $null -eq $orbit) {
            Fail $src "modifiers 不能为空（没有 charge/gravity/omnipull/trail/burst/meteor/orbit 时）"
        }
        foreach ($m in $mods) {
            if ($null -eq $m) { continue }
            $op = Prop $m 'op'
            if ($SkillOps -notcontains $op) { Fail $src ("modifier.op='{0}' 不合法" -f $op) }
            InRange $m 'duration' 0.0 120 $src
            InRange $m 'factor' 0.0 1.0 $src
            InRange $m 'value' -100000 100000 $src
            InRange $m 'minSpeed' 0 1800 $src
            InRange $m 'push' 0 600 $src
            if ($op -eq 'pierce' -and [double](Prop $m 'value') -le 0) {
                Fail $src "pierce 的 value（每次穿过的伤害）必须大于 0"
            }
        }

        if ($null -ne $gravity) {
            InRange $gravity 'range' 1 2000 $src
            InRange $gravity 'rangeMax' 1 2000 $src
            InRange $gravity 'accel' 0 6000 $src
            InRange $gravity 'coreFactor' 0.01 1.0 $src
            InRange $gravity 'damage' 0 500 $src
            InRange $gravity 'damageMax' 0 500 $src
            InRange $gravity 'growthSeconds' 0.1 600 $src
            InRange $gravity 'dpsEdge' 0 100 $src
            InRange $gravity 'dpsCenter' 0 100 $src
            InRange $gravity 'tickInterval' 0.01 10 $src
            InRange $gravity 'teleportGuard' 0 30 $src
            InRange $gravity 'teleportMinDist' 0 3000 $src
            $dmg = Prop $gravity 'damage'
            $dmgMax = Prop $gravity 'damageMax'
            if ($null -ne $dmg -and $null -ne $dmgMax -and [double]$dmgMax -lt [double]$dmg) {
                Fail $src "gravity.damageMax 不能小于 damage（否则伤害不成长）"
            }
            $rangeMax = Prop $gravity 'rangeMax'
            $rangeMin = Prop $gravity 'range'
            if ($null -ne $rangeMax -and $null -ne $rangeMin -and [double]$rangeMax -lt [double]$rangeMin) {
                Fail $src "gravity.rangeMax 不能小于 range（否则越打越小）"
            }
        }

        if ($null -ne $omnipull) {
            InRange $omnipull 'rangeFrom' 1 2000 $src
            InRange $omnipull 'rangeTo' 1 2000 $src
            InRange $omnipull 'accel' 0 6000 $src
            InRange $omnipull 'durationFrom' 0.2 20 $src
            InRange $omnipull 'durationTo' 0.2 20 $src
            InRange $omnipull 'damageFrom' 0 500 $src
            InRange $omnipull 'damageTo' 0 500 $src
            InRange $omnipull 'growthSeconds' 0.1 600 $src
            InRange $omnipull 'dpsEdge' 0 100 $src
            InRange $omnipull 'dpsCenter' 0 100 $src
            if ([double](Prop $omnipull 'rangeTo') -lt [double](Prop $omnipull 'rangeFrom')) {
                Fail $src "omnipull.rangeTo 不能小于 rangeFrom（越放越弱）"
            }
            if ([double](Prop $omnipull 'durationTo') -lt [double](Prop $omnipull 'durationFrom')) {
                Fail $src "omnipull.durationTo 不能小于 durationFrom（越放越短）"
            }
        }

        if ($null -ne $trail) {
            InRange $trail 'radius' 1 400 $src
            InRange $trail 'life' 0 60 $src
            InRange $trail 'lifeMax' 0 60 $src
            InRange $trail 'growthSeconds' 0.1 600 $src
            InRange $trail 'spacing' 0 600 $src
            InRange $trail 'maxPatches' 1 64 $src
            InRange $trail 'selfScale' 0.5 4 $src
            InRange $trail 'foeScale' 0.01 1 $src
            InRange $trail 'foeSpeedFloor' 0 1200 $src
            InRange $trail 'chillSeconds' 0 30 $src
            InRange $trail 'chillDecay' 0 1 $src
            InRange $trail 'dps' 0 100 $src
            InRange $trail 'burstDamage' 0 500 $src
            InRange $trail 'frozenSeconds' 0 10 $src
            InRange $trail 'frozenScale' 0 1 $src
            InRange $trail 'frozenDamageScale' 1 10 $src
            $trailLife = [double](Prop $trail 'life')
            if ($trailLife -gt 0 -and [double](Prop $trail 'lifeMax') -lt $trailLife) {
                Fail $src "trail.lifeMax 不能小于 life（否则痕迹不会变长）"
            }
            if ([double](Prop $trail 'selfScale') -lt 1.0) {
                Fail $src "trail.selfScale 不能小于 1（自己的痕迹反而拖慢自己）"
            }
        }

        $burst = Prop $d 'burst'
        if ($null -ne $burst) {
            InRange $burst 'threshold' 1 1800 $src
            InRange $burst 'thresholdStep' 0 1800 $src
            InRange $burst 'thresholdMax' 0 1800 $src
            InRange $burst 'cooldown' 0 60 $src
            InRange $burst 'resetSpeed' 0 1800 $src
            InRange $burst 'selfDamage' 0 500 $src
            InRange $burst 'radius' 1 1000 $src
            InRange $burst 'damage' 0 500 $src
            InRange $burst 'push' 0 600 $src
            if ([double](Prop $burst 'resetSpeed') -ge [double](Prop $burst 'threshold')) {
                Fail $src "burst.resetSpeed 必须小于 threshold（否则会连环爆）"
            }
        }

        $meteor = Prop $d 'meteor'
        if ($null -ne $meteor) {
            InRange $meteor 'count' 1 64 $src
            InRange $meteor 'spread' 0 10 $src
            InRange $meteor 'fallTime' 0.01 5 $src
            InRange $meteor 'radius' 1 400 $src
            InRange $meteor 'damage' 0 500 $src
            InRange $meteor 'selfHeal' 0 200 $src
        }

        $orbit = Prop $d 'orbit'
        if ($null -ne $orbit) {
            InRange $orbit 'count' 1 8 $src
            InRange $orbit 'countMax' 1 8 $src
            InRange $orbit 'growthSeconds' 0.1 600 $src
            InRange $orbit 'radius' 1 400 $src
            InRange $orbit 'orbRadius' 0.5 60 $src
            InRange $orbit 'spinDeg' -720 720 $src
            InRange $orbit 'damage' 0 500 $src
            InRange $orbit 'push' 0 600 $src
            InRange $orbit 'respawn' 0 30 $src
            $orbCount = Prop $orbit 'count'
            $orbMax = Prop $orbit 'countMax'
            if ($null -ne $orbCount -and $null -ne $orbMax -and [int]$orbMax -lt [int]$orbCount) {
                Fail $src "orbit.countMax 不能小于 count（否则球会越打越少）"
            }
        }

        $vfxs = ArrOf $d 'vfx'
        foreach ($v in $vfxs) {
            if ($null -eq $v) { continue }
            if ($VfxTypes -notcontains (Prop $v 'type')) { Fail $src ("vfx.type='{0}' 不合法" -f (Prop $v 'type')) }
            if ($VfxOns -notcontains (Prop $v 'on')) { Fail $src ("vfx.on='{0}' 不合法" -f (Prop $v 'on')) }
            CheckColor $v 'color' $src
        }

        $SkillCount++
    }
} else {
    Fail 'skills/' '目录不存在'
}

# ---- characters ----------------------------------------------------------
if (Test-Path $CharDir) {
    Get-ChildItem $CharDir -Directory | Sort-Object Name | ForEach-Object {
        $dirName = $_.Name
        $src = "characters/" + $dirName
        $jsonPath = Join-Path $_.FullName 'character.json'
        if (-not (Test-Path $jsonPath)) { Fail $src "缺少 character.json"; return }

        $d = Read-Json $jsonPath $src
        if ($null -eq $d) { return }

        $id = Prop $d 'id'
        if ($null -eq $id) { Fail $src "缺少 id" }
        elseif ($id -ne $dirName) { Fail $src ("id='{0}' 与目录名不一致" -f $id) }

        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }

        $skin = Prop $d 'skin'
        if (-not (Need $d 'skin' $src)) { } 
        if ($null -ne $skin) {
            $tex = Prop $skin 'texture'
            if (-not $tex) { Fail $src "skin.texture 不能为空" }
            elseif (-not (Test-Path (Join-Path $_.FullName $tex))) { Fail $src ("贴图不存在: " + $tex) }
            InRange $skin 'scale' 0.1 8 $src
            CheckColor $skin 'tint' $src
            $shape = Prop $skin 'shape'
            if ($null -ne $shape -and $shape -notin @('sprite', 'triangle')) {
                Fail $src ("skin.shape 只能是 sprite 或 triangle: " + $shape)
            }
        }

        $hitbox = Prop $d 'hitbox'
        if (-not (Need $d 'hitbox' $src)) { }
        if ($null -ne $hitbox) {
            if ((Prop $hitbox 'shape') -ne 'circle') { Fail $src "hitbox.shape 目前只支持 'circle'" }
            InRange $hitbox 'radius' 6 120 $src
            InRange $hitbox 'contact' 0 10 $src
        }

        $stats = Prop $d 'stats'
        if (-not (Need $d 'stats' $src)) { }
        if ($null -ne $stats) {
            InRange $stats 'mass' 0.2 20 $src
            InRange $stats 'massMax' 0 20 $src
            InRange $stats 'massRamp' 0 600 $src
            InRange $stats 'restitution' 0.0 1.0 $src
            InRange $stats 'maxHp' 10 10000 $src
            InRange $stats 'startSpeed' 0 1800 $src
            $massMax = Prop $stats 'massMax'
            $mass = Prop $stats 'mass'
            if ($null -ne $massMax -and $null -ne $mass -and [double]$massMax -gt 0 -and [double]$massMax -lt [double]$mass) {
                Fail $src "stats.massMax 不能小于 mass（否则越打越轻）"
            }
        }

        if (-not (Need $d 'skills' $src)) { }
        $skills = ArrOf $d 'skills'
        # 规则：每个角色最多 1 个主动技能（cooldown / manual），被动不限
        $activeSkills = @()
        foreach ($s in $skills) {
            if (-not $SkillIds.ContainsKey($s)) { Fail $src ("引用了不存在的技能: " + $s); continue }
            $kind = $SkillTriggerKinds[$s]
            if ($kind -eq 'cooldown' -or $kind -eq 'manual') { $activeSkills += $s }
        }
        if ($activeSkills.Count -gt 1) {
            Fail $src ("每个角色最多 1 个主动技能（cooldown/manual），当前 {0} 个: {1}" -f $activeSkills.Count, ($activeSkills -join ', '))
        }

        $CharCount++
    }
} else {
    Fail 'characters/' '目录不存在'
}

# ---- maps ----------------------------------------------------------------
if (Test-Path $MapDir) {
    Get-ChildItem $MapDir -Directory | Sort-Object Name | ForEach-Object {
        $dirName = $_.Name
        $src = "maps/" + $dirName
        $jsonPath = Join-Path $_.FullName 'map.json'
        if (-not (Test-Path $jsonPath)) { Fail $src "缺少 map.json"; return }

        $d = Read-Json $jsonPath $src
        if ($null -eq $d) { return }

        if ((Prop $d 'id') -ne $dirName) { Fail $src "id 与目录名不一致" }
        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }

        $size = ArrOf $d 'size'
        if ($size.Count -ne 2) { Fail $src "size 必须是 [w, h]" }
        else {
            if ([double]$size[0] -lt 640 -or [double]$size[0] -gt 3840) { Fail $src ("size[0]={0} 超出 640-3840" -f $size[0]) }
            if ([double]$size[1] -lt 480 -or [double]$size[1] -gt 2160) { Fail $src ("size[1]={0} 超出 480-2160" -f $size[1]) }
        }

        $spawns = ArrOf $d 'spawns'
        if ($spawns.Count -lt 2) { Fail $src ("spawns 至少 2 个（候选池），当前 " + $spawns.Count) }
        InRange $d 'spawnMinDistanceRatio' 0.05 0.9 $src
        foreach ($s in $spawns) {
            if ($null -eq $s) { continue }
            $dir = ArrOf $s 'dir'
            if ($dir.Count -ne 2 -or ([double]$dir[0] -eq 0 -and [double]$dir[1] -eq 0)) {
                Fail $src "spawns[].dir 必须是非零二维向量"
            }
        }

        # 出生点静态合法性（与 ContentLoader 同口径）。球半径按全体角色最大值算：
        # 加载期还不知道哪个点配哪个角色，只能保守取最大。
        if ($size.Count -eq 2) {
            $maxRadius = 18.0
            if (Test-Path $CharDir) {
                foreach ($cdir in @(Get-ChildItem $CharDir -Directory)) {
                    $charJson = Join-Path $cdir.FullName 'character.json'
                    if (-not (Test-Path $charJson)) { continue }
                    $charDef = $null
                    try { $charDef = (Get-Content -Raw -Encoding UTF8 $charJson | ConvertFrom-Json) } catch { }
                    $charHitbox = Prop $charDef 'hitbox'
                    if ($null -eq $charHitbox) { continue }
                    $charRadius = Prop $charHitbox 'radius'
                    if ($null -ne $charRadius -and [double]$charRadius -gt $maxRadius) {
                        $maxRadius = [double]$charRadius
                    }
                }
            }

            $w = [double]$size[0]
            $h = [double]$size[1]
            $wall = 6.0
            $theme = Prop $d 'theme'
            if ($null -ne $theme) {
                $wt = Prop $theme 'wallThickness'
                if ($null -ne $wt) { $wall = [double]$wt }
            }
            $inset = $wall + $maxRadius + 8.0
            $spawnObstacles = ArrOf $d 'obstacles'
            $spawnIdx = 0
            foreach ($s in $spawns) {
                if ($null -eq $s) { $spawnIdx++; continue }
                $pos = ArrOf $s 'pos'
                if ($pos.Count -ne 2) {
                    Fail $src ("spawns[{0}].pos 必须是二维坐标" -f $spawnIdx)
                    $spawnIdx++
                    continue
                }
                $px = [double]$pos[0]
                $py = [double]$pos[1]
                if ($px -lt $inset -or $py -lt $inset -or $px -gt ($w - $inset) -or $py -gt ($h - $inset)) {
                    Fail $src ("spawns[{0}] 离墙太近：需 ≥ {1} px（球半径按最大角色算）" -f $spawnIdx, [int]$inset)
                }
                foreach ($o in $spawnObstacles) {
                    if ($null -eq $o) { continue }
                    $opos = ArrOf $o 'pos'
                    if ($opos.Count -ne 2) { continue }
                    $odx = $px - [double]$opos[0]
                    $ody = $py - [double]$opos[1]
                    $reach = $maxRadius + 30.0
                    if ((Prop $o 'shape') -eq 'circle') {
                        $sumReach = [double](Prop $o 'radius') + $reach
                        if ($odx * $odx + $ody * $ody -lt $sumReach * $sumReach) {
                            Fail $src ("spawns[{0}] 压在圆形障碍上（净空 30 px）" -f $spawnIdx)
                        }
                    } else {
                        $osz = ArrOf $o 'size'
                        if ($osz.Count -ne 2) { continue }
                        $ox = [Math]::Abs($odx) - ([double]$osz[0] / 2.0)
                        $oy = [Math]::Abs($ody) - ([double]$osz[1] / 2.0)
                        if ($ox -lt 0) { $ox = 0 }
                        if ($oy -lt 0) { $oy = 0 }
                        if ($ox * $ox + $oy * $oy -lt $reach * $reach) {
                            Fail $src ("spawns[{0}] 压在矩形障碍上（净空 30 px）" -f $spawnIdx)
                        }
                    }
                }
                $spawnIdx++
            }

            # 池里至少要有一对满足最小间距的点，否则开局必然抽不出合法组合。
            $ratio = 0.25
            $ratioVal = Prop $d 'spawnMinDistanceRatio'
            if ($null -ne $ratioVal) { $ratio = [double]$ratioVal }
            $shortSide = [Math]::Min($w, $h) - $wall * 2.0
            if ($shortSide -lt 64) { $shortSide = 64 }
            $minSpawnDist = $shortSide * $ratio
            $pairOk = $false
            for ($si = 0; $si -lt $spawns.Count; $si++) {
                for ($sj = $si + 1; $sj -lt $spawns.Count; $sj++) {
                    $pi = ArrOf $spawns[$si] 'pos'
                    $pj = ArrOf $spawns[$sj] 'pos'
                    if ($pi.Count -eq 2 -and $pj.Count -eq 2) {
                        $ddx = [double]$pi[0] - [double]$pj[0]
                        $ddy = [double]$pi[1] - [double]$pj[1]
                        if ($ddx * $ddx + $ddy * $ddy -ge $minSpawnDist * $minSpawnDist) { $pairOk = $true }
                    }
                }
            }
            if (-not $pairOk -and $spawns.Count -ge 2) {
                Fail $src ("spawns 里没有任何一对点的间距 ≥ {0} px" -f [int]$minSpawnDist)
            }
        }

        $phys = Prop $d 'physics'
        if ($null -ne $phys) {
            InRange $phys 'wallRestitution' 0.0 1.0 $src
            InRange $phys 'bounceJitterDeg' 0.0 5.0 $src
            InRange $phys 'maxSpeed' 100 5000 $src
            InRange $phys 'damageScale' 0.0 10 $src
            $esc = Prop $phys 'escape'
            if ($null -ne $esc) {
                InRange $esc 'speed' 0 1200 $src
                InRange $esc 'seconds' 0 30 $src
                InRange $esc 'boost' 0 5000 $src
                InRange $esc 'cooldown' 0 60 $src
            }
        }

        $shrink = Prop $d 'shrink'
        if ($null -ne $shrink) {
            InRange $shrink 'firstAt' 5 300 $src
            InRange $shrink 'interval' 3 120 $src
            InRange $shrink 'step' 0.01 0.2 $src
            InRange $shrink 'minInset' 0.0 1.0 $src
            InRange $shrink 'damagePerSec' 0.0 50 $src
            InRange $shrink 'lullTrigger' 0.0 60 $src
        }

        $obstacles = ArrOf $d 'obstacles'
        if ($obstacles.Count -gt 12) { Fail $src "obstacles 最多 12 个" }

        # 随机事件模板：位置不写，运行时用独立 Rng 抽样
        CheckHazards $src (ArrOf $d 'hazards') $true

        # 缩圈压碎障碍的爆炸伤害（不写就是关的）
        $crush = Prop $d 'crush'
        if ($null -ne $crush) {
            InRange $crush 'radius' 20 600 $src
            InRange $crush 'damage' 0 500 $src
            if ((Prop $crush 'enabled') -eq $true -and [double](Prop $crush 'damage') -le 0) {
                Fail $src "crush 开着但 damage 是 0（等于只冒个特效）"
            }
        }

        $MapCount++
    }
} else {
    Fail 'maps/' '目录不存在'
}

# 全局默认事件表：地图的 map.json 没写 hazards 时整套继承它。
# 这个文件缺失 = 新地图彻底没有随机事件，所以按 error 处理。
$DefaultHazards = Join-Path $Root 'hazards\default.json'
if (-not (Test-Path $DefaultHazards)) {
    Fail 'hazards/default' '缺少 default.json：没写 hazards 的地图将不会有任何随机事件'
} else {
    $defaultJson = Read-Json $DefaultHazards 'hazards/default'
    if ($null -ne $defaultJson) {
        if ($null -eq (Prop $defaultJson 'hazards')) {
            Fail 'hazards/default' '缺少 hazards 数组'
        } else {
            CheckHazards 'hazards/default' (Prop $defaultJson 'hazards') $false
        }
    }
}

# 空目录：loader 要求 characters/ 与 maps/ 都非空，否则拒绝启动。
# 不拦的话这里会打 [ok] exit 0，是最典型的「门禁绿、游戏起不来」。
if ($CharCount -eq 0) { Fail 'characters/' '没有解析到任何角色（loader 会拒绝启动）' }
if ($MapCount -eq 0) { Fail 'maps/' '没有解析到任何地图（loader 会拒绝启动）' }

# ---- summary -------------------------------------------------------------
Write-Host ''
if ($script:Errors -gt 0) {
    Write-Host ("FAILED: {0} error(s), {1} warning(s)" -f $script:Errors, $script:Warns) -ForegroundColor Red
    exit 1
}
Pass ("{0} characters, {1} skills, {2} maps" -f $CharCount, $SkillCount, $MapCount)
if ($script:Warns -gt 0) { Write-Host ("{0} warning(s)" -f $script:Warns) -ForegroundColor Yellow }
exit 0
