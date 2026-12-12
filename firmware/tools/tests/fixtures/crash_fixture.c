int fixture_leaf(int value);
int fixture_caller(int value);
void fixture_start(void);

int fixture_leaf(int value)
{
    return value * 3;
}

int fixture_caller(int value)
{
    return fixture_leaf(value) + 1;
}

void fixture_start(void)
{
    (void)fixture_caller(2);
}
