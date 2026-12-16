// DOM regression against the generated budget.html, evaluated after the initial page load.
(()=>{
    const counts={views:0,table:0,partial:0,noArm:0};
    const check=(x,m)=>{if(!x) throw Error(m+' '+by('record').value+' '+arm)};
    check(by('record').value==='play-90'&&arm==='ablation','initial');
    check(by('explain').textContent.includes('合计少 2 次访问'),'difference');
    by('next').click();by('prev').click();check(by('record').value==='play-90','navigation');
    for(const [j,v] of [194,68,20,4,11,16,13].entries()){
        by('scope').selectedIndex=j;by('scope').onchange();
        check(by('record').options.length===v,'filters');
    }
    for(const b of document.querySelectorAll('[data-key]')){b.click();check(by('record').value===b.dataset.key,'examples');}
    for(const [i,r] of inputs.entries()){
      if(!(1280===innerWidth||320===innerWidth)&&i%23&& !r.ablation&&!turns.has(id(r)))continue;
      by('record').selectedIndex=i;by('record').onchange();
      for(const k of Object.keys(arms)){
        by(k).click();
        if(!r[k]){check(by(k).disabled&&arm!==k,'absent arm');counts.noArm++;continue}
        const val=r[k];check(arm===k&&by(k).getAttribute('aria-pressed')==='true','active');
        check(by('spent').textContent===val.paid+' / 96','paid');
        const list=[...document.querySelectorAll('#entries tbody tr')];
        check(list.length===val.candidates.length,'candidates');
        for(const [a,el]of list.entries()){
          const c=val.candidates[a],d=el.cells;
          check(d[0].textContent.startsWith('#'+c[0]+' ')&&Number(d[1].textContent)===c[2]&&Number(d[2].textContent)===c[3]&&Number(d[3].textContent)===c[3]-r.before.candidates.find(y=>y[0]===c[0])[3]&&el.classList.contains('win')===!!c[7],'candidate values');
          check(d[5].textContent===(c[4]===3?String(c[6]):'—'),'score');
        }
        const tab=document.querySelector('#rounds>table');
        const rows=[...tab.tBodies[0].rows];
        check(rows.filter(z=>z.cells[z.cells.length-1].textContent==='计入').length===val.draws,'votes');
        counts.partial+=rows.length-val.draws;
        document.querySelector('details').open=true;
        check(document.querySelectorAll('details tbody tr').length===val.events.length,'trials');
        check(document.documentElement.scrollWidth<=innerWidth+1,'overflow');
        check([...document.querySelectorAll('table,button,select')].every(el=>el.getBoundingClientRect().right<=innerWidth+1),'width');
        counts.table+=list.length;
        counts.views++;
      }
    }
    return counts;
   })();
