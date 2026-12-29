export const plantSeasons=Object.freeze(['peak','spring','summer','autumn','winter'])

export function seasonName(value){
  if(!plantSeasons.includes(value))throw new RangeError('Unknown season')
  return value
}

// Peak is a neutral studio setting. The host chooses the actual date
// and advances growth and ripening separately.
export function inSeason(profile,season){
  if(season==='peak')return true
  if(profile.spring)return season==='spring'
  return season!=='winter'||!(profile.annual||profile.floating||profile.dormant)
}

export function seasonalDrying(season){
  return season==='winter'?1:season==='autumn'?.58:0
}

export function winterLeaves(name,profile){
  if(profile.submerged)return 1
  if(profile.evergreen||name==='ivy'||name==='stonecrop'||name==='wallFern')return .88
  if(profile.basal)return .67
  if(name==='woodFern')return .49
  if(name==='bracken')return .68
  if(name==='ostrichFern')return .29
  if(name==='reeds'||name==='hay'||name==='dryStems')return .78
  if(name==='rush'||name==='sedge'||name==='cattail'||name==='yellowIris')return .53
  return 0
}

export function undergroundEnabled(profile,option=false){
  if(typeof option!=='boolean')throw new TypeError('underground must be a boolean')
  if(option&&profile.harvest!=='lift')throw new RangeError('underground requires a root crop')
  return option
}

export function winterFruit(name){
  if(name==='redCurrant'||name==='dandelion'||name==='bramble')return 0
  if(name==='shrubRose')return .59
  if(name==='teasel'||name==='dryStems')return 1
  return .37
}
