import re

with open('E:\\OS\\WacOS\\src\\ajustes\\main.cpp', 'r', encoding='utf-8') as f:
    content = f.read()

old = 'ink.r = std::min(1.f, ink.r * 1.15f + 0.08f); ink.g = std::min(1.f, ink.g * 1.15f + 0.08f); ink.b = std::min(1.f, ink.b * 1.15f + 0.08f);'
new = 'ink.r = std::min(1.f, ink.r * 1.30f + 0.10f); ink.g = std::min(1.f, ink.g * 1.30f + 0.10f); ink.b = std::min(1.f, ink.b * 1.30f + 0.10f);  // Aumentado para modo escuro'

if old in content:
    content = content.replace(old, new)
    with open('E:\\OS\\WacOS\\src\\ajustes\\main.cpp', 'w', encoding='utf-8') as f:
        f.write(content)
    print('Substitution bem-sucedida!')
else:
    print('Padrão não encontrado')
